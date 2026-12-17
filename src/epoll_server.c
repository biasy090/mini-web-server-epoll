/* 每 worker 一个单线程事件循环。
 *
 * 相对旧实现的关键变化（对应缺陷清单 D10~D13/D19/D20）：
 *  - 用 conn_t 连接对象代替 last_active[fd] 数组：fd 表按 RLIMIT_NOFILE 动态分配，
 *    不再有固定 1024 的越界写；
 *  - 读缓冲 + Content-Length 收满 + 粘包切分，支持半包与 pipeline；
 *  - 响应拆成"头 + 文件体"，文件用 sendfile 零拷贝发送，不再受 4KB 限制；
 *  - 部分写 / EAGAIN 时挂起并注册 EPOLLOUT，发完再继续；
 *  - 超时回收走 LRU 头扫描，不在事件批次中途关闭待处理 fd；
 *  - max_clients 真正生效，超限直接回 503；
 *  - 停机时不再 usleep 空转，改为限时把未发完的响应发出去。
 */
#include "epoll_server.h"
#include "request_handler.h"
#include "log.h"
#include "config.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <signal.h>
#include <time.h>
#include <sys/socket.h>
#include <sys/sendfile.h>
#include <sys/resource.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <sys/epoll.h>

#define MAX_EVENTS 128
#define MAX_PIPELINE_PER_ROUND 16      /* 单次事件最多连续处理多少个请求 */

typedef struct conn {
    int fd;                            /* -1 表示已关闭 */
    int dead;
    char ip[32];
    char *in;                          /* 读缓冲，容量 max_request_bytes */
    size_t in_cap;
    size_t in_len;
    char hdr[RESP_BUF];                /* 待发送的响应头 */
    size_t hdr_len;
    size_t hdr_off;
    int body_fd;                       /* 静态文件 fd，-1 表示无 */
    long body_len;                     /* 文件体剩余字节 */
    off_t body_off;
    int pending;                       /* 1 = 还有数据没发完，已注册 EPOLLOUT */
    int close_after;                   /* 1 = 发完即关闭 */
    unsigned long long req_start_us;
    time_t last_active;
    struct conn *prev, *next;          /* 按活跃时间排序的 LRU 链 */
    struct conn *gnext;                /* 回收链 */
} conn_t;

static volatile sig_atomic_t worker_stop = 0;
static pid_t self_pid = 0;

static int g_epfd = -1;
static conn_t **g_slots = NULL;
static int g_slot_cnt = 0;
static conn_t *g_lru_head = NULL;
static conn_t *g_lru_tail = NULL;
static conn_t *g_graveyard = NULL;
static int g_conn_total = 0;
static conn_t g_listen_marker;

static unsigned long long now_us(void)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) return 0;
    return (unsigned long long)ts.tv_sec * 1000000ULL + (unsigned long long)ts.tv_nsec / 1000ULL;
}

static void worker_sig_handler(int sig)
{
    (void)sig;
    worker_stop = 1;
}

static void install_signals(void)
{
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = worker_sig_handler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;                    /* 不设 SA_RESTART：需要 epoll_wait 及时返回 */
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = SIG_IGN;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGPIPE, &sa, NULL);
}

static void lru_unlink(conn_t *c)
{
    if (c->prev) c->prev->next = c->next; else if (g_lru_head == c) g_lru_head = c->next;
    if (c->next) c->next->prev = c->prev; else if (g_lru_tail == c) g_lru_tail = c->prev;
    c->prev = c->next = NULL;
}

static void lru_append(conn_t *c)
{
    c->prev = g_lru_tail;
    c->next = NULL;
    if (g_lru_tail) g_lru_tail->next = c;
    else g_lru_head = c;
    g_lru_tail = c;
}

static void lru_touch(conn_t *c)
{
    if (g_lru_tail == c) return;
    lru_unlink(c);
    lru_append(c);
}

static int epoll_arm(conn_t *c, int want_write)
{
    if (!c || c->dead || c->fd < 0) return -1;
    struct epoll_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.data.ptr = c;
    ev.events = EPOLLIN | EPOLLET | (want_write ? EPOLLOUT : 0);
    if (epoll_ctl(g_epfd, EPOLL_CTL_MOD, c->fd, &ev) < 0) return -1;
    return 0;
}

/* 关闭连接：先从 fd 表摘除，再关闭 fd/文件 fd，最后挂到回收链
 * （回收链在本轮事件处理结束后统一 free，避免本轮 events 里残留悬空指针） */
static void conn_close(conn_t *c)
{
    if (!c || c->dead) return;
    c->dead = 1;

    int fd = c->fd;
    if (fd >= 0)
    {
        if (fd < g_slot_cnt && g_slots[fd] == c) g_slots[fd] = NULL;
        epoll_ctl(g_epfd, EPOLL_CTL_DEL, fd, NULL);
        close(fd);
        c->fd = -1;
    }
    if (c->body_fd >= 0)
    {
        close(c->body_fd);
        c->body_fd = -1;
    }
    lru_unlink(c);
    c->gnext = g_graveyard;
    g_graveyard = c;
    if (g_conn_total > 0) g_conn_total--;
}

static void conn_reap(void)
{
    conn_t *c = g_graveyard;
    while (c)
    {
        conn_t *n = c->gnext;
        free(c->in);
        c->in = NULL;
        free(c);
        c = n;
    }
    g_graveyard = NULL;
}

static conn_t* conn_new(int fd, size_t cap)
{
    conn_t *c = calloc(1, sizeof(conn_t));
    if (!c) return NULL;
    c->in = malloc(cap);
    if (!c->in) { free(c); return NULL; }
    c->fd = fd;
    c->in_cap = cap;
    c->body_fd = -1;
    return c;
}

/* 发送"头 + 文件体"：返回 1 = 还有剩余（已注册 EPOLLOUT），0 = 发完，-1 = 连接已关闭 */
static int conn_flush(conn_t *c)
{
    if (!c || c->dead) return -1;

    while (c->hdr_off < c->hdr_len)
    {
        ssize_t w = write(c->fd, c->hdr + c->hdr_off, c->hdr_len - c->hdr_off);
        if (w > 0) { c->hdr_off += (size_t)w; continue; }
        if (w < 0 && errno == EINTR) continue;
        if (w < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
        {
            c->pending = 1;
            epoll_arm(c, 1);
            return 1;
        }
        conn_close(c);
        return -1;
    }

    while (c->body_len > 0)
    {
        if (c->body_fd < 0) { c->body_len = 0; break; }
        ssize_t n = sendfile(c->fd, c->body_fd, &c->body_off, (size_t)c->body_len);
        if (n > 0) { c->body_len -= (long)n; continue; }
        if (n < 0 && errno == EINTR) continue;
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
        {
            c->pending = 1;
            epoll_arm(c, 1);
            return 1;
        }
        if (n == 0) { c->body_len = 0; break; }     /* 文件被截断，按发送结束处理 */
        conn_close(c);
        return -1;
    }

    if (c->body_fd >= 0)
    {
        close(c->body_fd);
        c->body_fd = -1;
    }
    c->hdr_off = 0;
    c->hdr_len = 0;
    c->pending = 0;
    return 0;
}

/* 把响应包挂到连接上等待发送。file_fd 的所有权转移到连接，发送完由网络层关闭。 */
static void conn_queue(conn_t *c, const HttpResponsePackage *pkg, int force_close, int is_head)
{
    if (!c || c->dead || !pkg) return;

    size_t hl = (size_t)pkg->buf_len;
    if (hl >= sizeof(c->hdr)) hl = sizeof(c->hdr) - 1;
    memcpy(c->hdr, pkg->resp_buf, hl);
    c->hdr[hl] = '\0';
    c->hdr_len = hl;
    c->hdr_off = 0;
    c->pending = 0;

    c->body_fd = pkg->file_fd;
    c->body_len = pkg->file_len;
    c->body_off = 0;

    if (is_head)
    {
        /* HEAD：只回头部；Content-Length 保留原值，但不发送消息体 */
        char *sep = strstr(c->hdr, "\r\n\r\n");
        if (sep) c->hdr_len = (size_t)(sep - c->hdr) + 4;
        if (c->body_fd >= 0) { close(c->body_fd); c->body_fd = -1; }
        c->body_len = 0;
    }

    c->close_after = force_close || (pkg->keep_alive == 0);
    c->last_active = time(NULL);
}

static int conn_process_input(conn_t *c, server_config_t *cfg, user_service_t *svc);

/* 处理一次发送结果；返回 1 = 已关闭或还在挂起（调用方应停止本轮处理），0 = 已发完 */
static int conn_finish_send(conn_t *c)
{
    int rc = conn_flush(c);
    if (rc < 0) return 1;
    if (rc == 1) return 1;

    epoll_arm(c, 0);
    if (c->close_after) { conn_close(c); return 1; }
    return 0;
}

static int conn_process_input(conn_t *c, server_config_t *cfg, user_service_t *svc)
{
    int handled = 0;

    while (!c->dead && c->in_len > 0 && handled < MAX_PIPELINE_PER_ROUND)
    {
        HttpRequest req;
        int consumed = 0;
        int rc = http_parse(c->in, (int)c->in_len, &req, &consumed);

        if (rc == HTTP_PARSE_INCOMPLETE)
        {
            /* 缓冲已满仍拼不出完整请求 => 请求超限 */
            if (c->in_len >= c->in_cap)
            {
                HttpResponsePackage pkg;
                http_make_response(HTTP_PAYLOAD_TOO_LARGE, req.uri, 0, NULL, &pkg);
                conn_queue(c, &pkg, 1, 0);
                conn_finish_send(c);
                return 1;
            }
            return 0;
        }
        if (rc != HTTP_PARSE_OK)
        {
            http_status_code_t st = HTTP_BAD_REQUEST;
            if (rc == HTTP_PARSE_TOO_LARGE)      st = HTTP_PAYLOAD_TOO_LARGE;
            else if (rc == HTTP_PARSE_URI_LONG)  st = HTTP_URI_TOO_LONG;

            HttpResponsePackage pkg;
            http_make_response(st, "", 0, NULL, &pkg);
            conn_queue(c, &pkg, 1, 0);
            conn_finish_send(c);
            return 1;
        }

        /* 完整请求：业务分发 */
        HttpResponsePackage pkg;
        if (route_dispatch(&req, svc, cfg, HTTP_OK, &pkg) != 0)
        {
            http_make_response(HTTP_SERVER_ERR, req.uri, 0, NULL, &pkg);
        }

        unsigned long long t0 = c->req_start_us ? c->req_start_us : now_us();
        unsigned long long t1 = now_us();
        long cost_us = (long)(t1 >= t0 ? (t1 - t0) : 0);
        long out_len = (pkg.file_fd >= 0) ? (long)pkg.file_len : (long)pkg.buf_len;
        log_access(self_pid, c->fd, c->ip, req.method, req.uri, pkg.http_status,
                   cost_us, out_len, pkg.keep_alive);

        conn_queue(c, &pkg, 0, strcmp(req.method, "HEAD") == 0);

        if (consumed > 0 && (size_t)consumed <= c->in_len)
        {
            memmove(c->in, c->in + (size_t)consumed, c->in_len - (size_t)consumed);
            c->in_len -= (size_t)consumed;
        }
        c->req_start_us = t1;
        handled++;

        if (conn_finish_send(c) != 0) return 1;
    }
    return 0;
}

static void conn_on_writable(conn_t *c, server_config_t *cfg, user_service_t *svc)
{
    int rc = conn_flush(c);
    if (rc < 0) return;
    if (rc == 1) return;

    epoll_arm(c, 0);
    if (c->close_after) { conn_close(c); return; }
    if (c->in_len > 0) conn_process_input(c, cfg, svc);
}

static void conn_on_readable(conn_t *c, server_config_t *cfg, user_service_t *svc)
{
    if (c->dead) return;

    for (;;)
    {
        /* 缓冲满但还没解析出完整请求：先尝试解析，仍无进展就是超限 */
        if (c->in_len >= c->in_cap)
        {
            if (conn_process_input(c, cfg, svc)) return;
            if (c->in_len >= c->in_cap)
            {
                HttpResponsePackage pkg;
                http_make_response(HTTP_PAYLOAD_TOO_LARGE, "", 0, NULL, &pkg);
                conn_queue(c, &pkg, 1, 0);
                conn_flush(c);
                return;
            }
        }

        ssize_t r;
        do {
            r = read(c->fd, c->in + c->in_len, c->in_cap - c->in_len);
        } while (r < 0 && errno == EINTR);

        if (r > 0)
        {
            if (c->in_len == 0) c->req_start_us = now_us();
            c->in_len += (size_t)r;
            c->last_active = time(NULL);
            lru_touch(c);
            if (conn_process_input(c, cfg, svc)) return;
            continue;
        }
        if (r == 0)
        {
            /* 对端关闭：缓冲里已有的请求尽力应答一次；
             * 若只剩半截报文（比如 body 短于 Content-Length），回 400 再关，
             * 而不是静默断连让客户端干等。 */
            if (c->in_len > 0)
            {
                conn_process_input(c, cfg, svc);
                if (!c->dead && !c->pending && c->in_len > 0)
                {
                    HttpResponsePackage pkg;
                    http_make_response(HTTP_BAD_REQUEST, "", 0, NULL, &pkg);
                    conn_queue(c, &pkg, 1, 0);
                    conn_flush(c);
                    return;
                }
            }
            if (!c->dead)
            {
                if (c->pending) { c->close_after = 1; return; }
                conn_close(c);
            }
            return;
        }
        if (errno == EAGAIN || errno == EWOULDBLOCK)
        {
            conn_process_input(c, cfg, svc);
            return;
        }
        conn_close(c);
        return;
    }
}

static void accept_all(int listen_fd, server_config_t *cfg)
{
    for (;;)
    {
        struct sockaddr_in cli;
        socklen_t cli_len = sizeof(cli);
        int cfd = accept4(listen_fd, (struct sockaddr *)&cli, &cli_len, SOCK_NONBLOCK | SOCK_CLOEXEC);
        if (cfd < 0)
        {
            if (errno == EINTR) continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK) return;
            log_error_sys("accept failed");
            return;
        }

        /* fd 超出连接表范围：直接拒绝，杜绝数组越界 */
        if (cfd >= g_slot_cnt)
        {
            close(cfd);
            continue;
        }

        /* max_clients 真正生效：超过上限回 503 并关闭 */
        if (cfg->max_clients > 0 && g_conn_total >= cfg->max_clients)
        {
            const char reject[] =
                "HTTP/1.1 503 Service Unavailable\r\n"
                "Content-Length: 0\r\nConnection: close\r\n\r\n";
            ssize_t wr = write(cfd, reject, sizeof(reject) - 1);
            (void)wr;
            close(cfd);
            log_warn("reach max_clients, refuse new connection");
            continue;
        }

        conn_t *c = conn_new(cfd, (size_t)cfg->max_request_bytes);
        if (!c)
        {
            close(cfd);
            log_error_sys("alloc connection failed");
            continue;
        }
        c->last_active = time(NULL);
        c->req_start_us = now_us();
        inet_ntop(AF_INET, &cli.sin_addr, c->ip, sizeof(c->ip));

        struct epoll_event ev;
        memset(&ev, 0, sizeof(ev));
        ev.data.ptr = c;
        ev.events = EPOLLIN | EPOLLET;
        if (epoll_ctl(g_epfd, EPOLL_CTL_ADD, cfd, &ev) < 0)
        {
            log_error_sys("epoll_ctl add client failed");
            close(cfd);
            free(c->in);
            free(c);
            continue;
        }

        g_slots[cfd] = c;
        lru_append(c);
        g_conn_total++;
    }
}

/* 超时回收：LRU 链按活跃时间有序，从头部扫到第一个未超时的即可停止 */
static void conn_scan_timeout(int timeout_s)
{
    if (timeout_s <= 0) return;
    time_t now = time(NULL);
    while (g_lru_head && (now - g_lru_head->last_active) >= (time_t)timeout_s)
        conn_close(g_lru_head);
}

int worker_epoll_run(int listen_fd, server_config_t *cfg, user_service_t *svc)
{
    if (!cfg || !svc) return -1;

    self_pid = getpid();
    worker_stop = 0;
    install_signals();

    /* fd -> 连接表按 RLIMIT_NOFILE 分配，替代旧的固定 1024 数组 */
    {
        struct rlimit rl;
        long lim = 1024;
        if (getrlimit(RLIMIT_NOFILE, &rl) == 0 && rl.rlim_cur != RLIM_INFINITY)
            lim = (long)rl.rlim_cur;
        if (lim < 64) lim = 64;
        if (lim > (1 << 20)) lim = (1 << 20);
        g_slots = calloc((size_t)lim, sizeof(conn_t *));
        if (!g_slots)
        {
            log_error_sys("alloc conn table failed");
            return -1;
        }
        g_slot_cnt = (int)lim;
    }

    g_epfd = epoll_create1(EPOLL_CLOEXEC);
    if (g_epfd < 0)
    {
        log_error_sys("epoll create failed");
        free(g_slots); g_slots = NULL; g_slot_cnt = 0;
        return -1;
    }

    memset(&g_listen_marker, 0, sizeof(g_listen_marker));
    g_listen_marker.fd = listen_fd;
    g_listen_marker.body_fd = -1;
    {
        struct epoll_event ev;
        memset(&ev, 0, sizeof(ev));
        ev.data.ptr = &g_listen_marker;
        ev.events = EPOLLIN | EPOLLEXCLUSIVE;
        if (epoll_ctl(g_epfd, EPOLL_CTL_ADD, listen_fd, &ev) < 0)
        {
            log_error_sys("epoll_ctl add listen_fd failed");
            close(g_epfd); g_epfd = -1;
            free(g_slots); g_slots = NULL; g_slot_cnt = 0;
            return -1;
        }
    }

    struct epoll_event events[MAX_EVENTS];

    while (!worker_stop)
    {
        int n = epoll_wait(g_epfd, events, MAX_EVENTS, 100);
        if (n < 0)
        {
            if (errno == EINTR) continue;
            log_error_sys("epoll_wait error");
            break;
        }

        for (int i = 0; i < n; i++)
        {
            conn_t *c = (conn_t *)events[i].data.ptr;
            if (c == &g_listen_marker)
            {
                accept_all(listen_fd, cfg);
                continue;
            }
            if (!c || c->dead) continue;

            uint32_t evs = events[i].events;
            if (evs & (EPOLLERR | EPOLLHUP))
            {
                conn_close(c);
                continue;
            }
            if ((evs & EPOLLOUT) && c->pending) conn_on_writable(c, cfg, svc);
            if (!c->dead && (evs & EPOLLIN)) conn_on_readable(c, cfg, svc);
        }

        /* 事件处理完再回收超时连接，避免关掉本轮还没处理的 fd */
        conn_scan_timeout(cfg->http_keep_alive_timeout);
        conn_reap();
    }

    /* 优雅停机：限时把未发完的响应发出去，再统一关闭 */
    {
        int wait_ms = cfg->worker_shutdown_timeout_ms;
        if (wait_ms < 0) wait_ms = 0;
        time_t deadline = time(NULL) + (time_t)((wait_ms + 999) / 1000);

        while (g_conn_total > 0)
        {
            int had_pending = 0;
            for (int fd = 0; fd < g_slot_cnt; fd++)
            {
                conn_t *c = g_slots[fd];
                if (!c || c->dead) continue;
                if (c->pending)
                {
                    had_pending = 1;
                    if (conn_flush(c) == 0) epoll_arm(c, 0);
                }
            }
            conn_reap();
            conn_scan_timeout(1);
            if (!had_pending) break;
            if (time(NULL) >= deadline) break;
        }

        for (int fd = 0; fd < g_slot_cnt; fd++)
            if (g_slots[fd]) conn_close(g_slots[fd]);
        conn_reap();
    }

    close(g_epfd);
    g_epfd = -1;
    free(g_slots);
    g_slots = NULL;
    g_slot_cnt = 0;
    g_conn_total = 0;
    g_lru_head = g_lru_tail = NULL;
    return 0;
}
