#include "master.h"
#include "epoll_server.h"
#include "log.h"
#include "user_store.h"
#include "user_index.h"
#include "chinese_users.h" // P0新增
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <signal.h>
#include <sys/wait.h>
#include <time.h>

static volatile sig_atomic_t g_stop_flag = 0;
static volatile sig_atomic_t g_child_flag = 0;

/* 同一个 handler 处理三种信号：SIGCHLD 只置"有子进程变化"标记，
 * SIGINT/SIGTERM 置停止标记（async-signal-safe） */
static void master_sig_handler(int sig)
{
    if (sig == SIGCHLD) g_child_flag = 1;
    else g_stop_flag = 1;
}

static void install_master_signals(void)
{
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = master_sig_handler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;                  /* 不设 SA_RESTART，保证 sigsuspend 能被唤醒 */
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGCHLD, &sa, NULL);
}

int master_create_listen(server_config_t *cfg)
{
    if (!cfg) return -1;
    int fd = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0)
    {
        log_error_sys("create socket failed");
        return -1;
    }
    int opt = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
    setsockopt(fd, SOL_SOCKET, SO_REUSEPORT, &opt, sizeof(opt));

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(cfg->port);
    if (inet_pton(AF_INET, cfg->host, &addr.sin_addr) != 1)
    {
        /* 旧实现忽略返回值，非法 host 会静默变成 0.0.0.0(监听全部网卡) */
        log_error_sys("invalid host address in config");
        close(fd);
        return -1;
    }
    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0)
    {
        log_error_sys("bind port failed");
        close(fd);
        return -1;
    }
    if (listen(fd, LISTEN_BACKLOG) < 0)
    {
        log_error_sys("listen failed");
        close(fd);
        return -1;
    }
    return fd;
}

int master_init(MasterCtx *ctx, const char *conf_path)
{
    if (!ctx) return -1;
    memset(ctx, 0, sizeof(MasterCtx));
    ctx->listen_fd = -1;
    g_stop_flag = 0;
    g_child_flag = 0;

    /* 配置路径真正生效（旧实现永远读 conf/server.conf） */
    if (load_config(conf_path, &ctx->cfg) != 0)
    {
        fprintf(stderr, "[FATAL] load config failed: %s\n", conf_path ? conf_path : "conf/server.conf");
        return -1;
    }
    print_config(&ctx->cfg);

    if (log_init_all(ctx->cfg.access_log_path, ctx->cfg.system_log_path, ctx->cfg.log_max_size) != 0)
    {
        fprintf(stderr, "[FATAL] init log failed\n");
        return -1;
    }
    log_set_level(ctx->cfg.log_level);

    /* 初始化底层数据容器 */
    user_list_init(&ctx->user_list);
    ctx->user_list_inited = 1;
    user_index_init(&ctx->user_idx);
    if (user_load_from_csv(&ctx->user_list, "data/users.csv") != 0)
    {
        log_error_sys("load data/users.csv failed");
        fprintf(stderr, "[FATAL] load data/users.csv failed (run from project root?)\n");
        return -1;
    }
    user_index_build_shuffle(&ctx->user_idx, &ctx->user_list);

    chinese_user_list_init(&ctx->chinese_user_list);
    ctx->chinese_list_inited = 1;
    if (chinese_user_load_from_csv(&ctx->chinese_user_list, "data/chinese_users.csv") != 0)
    {
        log_error_sys("load data/chinese_users.csv failed");
        fprintf(stderr, "[FATAL] load data/chinese_users.csv failed (run from project root?)\n");
        return -1;
    }

    /* 风险5：初始化用户服务，绑定底层容器 */
    user_service_init(&ctx->user_svc, &ctx->user_list, &ctx->user_idx, &ctx->chinese_user_list);

    ctx->listen_fd = master_create_listen(&ctx->cfg);
    if (ctx->listen_fd < 0)
    {
        log_error_sys("create listen socket failed");
        return -1;
    }

    ctx->worker_cnt = ctx->cfg.worker_processes;
    ctx->worker_pids = calloc((size_t)ctx->worker_cnt, sizeof(pid_t));
    if (!ctx->worker_pids)
    {
        log_error_sys("alloc worker pid array failed");
        return -1;
    }

    install_master_signals();
    log_info_sys("master init complete");
    return 0;
}

static int master_spawn_worker(MasterCtx *ctx, int idx)
{
    pid_t pid = fork();
    if (pid < 0)
    {
        log_error_sys("fork worker failed");
        return -1;
    }
    if (pid == 0)
    {
        /* 子进程：只跑事件循环，退出走 _exit 避免重复刷父进程缓冲区 */
        worker_epoll_run(ctx->listen_fd, &ctx->cfg, &ctx->user_svc);
        _exit(0);
    }
    ctx->worker_pids[idx] = pid;
    char log_buf[128];
    snprintf(log_buf, sizeof(log_buf), "fork worker pid: %d", (int)pid);
    log_info_sys(log_buf);
    return 0;
}

int master_fork_workers(MasterCtx *ctx)
{
    if (!ctx || !ctx->worker_pids) return -1;
    int ok = 0;
    for (int i = 0; i < ctx->worker_cnt; i++)
        if (master_spawn_worker(ctx, i) == 0) ok++;
    if (ok == 0)
    {
        log_error_sys("all worker fork failed");
        return -1;
    }
    return 0;
}

static void master_reap_workers(MasterCtx *ctx)
{
    int status;
    pid_t pid;
    while ((pid = waitpid(-1, &status, WNOHANG)) > 0)
    {
        for (int i = 0; i < ctx->worker_cnt; i++)
        {
            if (ctx->worker_pids[i] == pid)
            {
                ctx->worker_pids[i] = 0;
                char log_buf[128];
                snprintf(log_buf, sizeof(log_buf), "worker %d exited (status=0x%x)", (int)pid, status);
                log_warn(log_buf);
            }
        }
    }
}

/* worker 异常退出后补位，避免容量永久下降 */
static void master_respawn_workers(MasterCtx *ctx)
{
    if (g_stop_flag || ctx->stop_flag) return;
    for (int i = 0; i < ctx->worker_cnt; i++)
    {
        if (ctx->worker_pids[i] <= 0)
        {
            log_warn("respawn missing worker");
            master_spawn_worker(ctx, i);
        }
    }
}

void master_run_loop(MasterCtx *ctx)
{
    sigset_t block, empty;
    sigemptyset(&block);
    sigaddset(&block, SIGINT);
    sigaddset(&block, SIGTERM);
    sigaddset(&block, SIGCHLD);
    sigemptyset(&empty);

    /* 阻塞这三种信号后"检查标志 + sigsuspend"才是原子操作，
     * 消除旧实现 pause() 与标志检查之间的信号丢失窗口（D17） */
    sigprocmask(SIG_BLOCK, &block, NULL);

    while (!ctx->stop_flag && !g_stop_flag)
    {
        if (g_child_flag)
        {
            g_child_flag = 0;
            master_reap_workers(ctx);
            master_respawn_workers(ctx);
        }
        if (ctx->stop_flag || g_stop_flag) break;
        sigsuspend(&empty);
    }

    sigprocmask(SIG_UNBLOCK, &block, NULL);
    log_info_sys("master receive exit signal, start terminate workers");
}

void master_terminate_workers(MasterCtx *ctx)
{
    for (int i = 0; i < ctx->worker_cnt; i++)
        if (ctx->worker_pids && ctx->worker_pids[i] > 0)
            kill(ctx->worker_pids[i], SIGTERM);

    /* 限时等待，超时强杀，保证停机不会卡死 */
    int wait_ms = ctx->cfg.worker_shutdown_timeout_ms;
    if (wait_ms <= 0) wait_ms = 3000;
    time_t deadline = time(NULL) + (time_t)((wait_ms + 999) / 1000) + 1;

    while (time(NULL) < deadline)
    {
        int alive = 0;
        for (int i = 0; i < ctx->worker_cnt; i++)
        {
            if (!ctx->worker_pids || ctx->worker_pids[i] <= 0) continue;
            int status;
            pid_t r = waitpid(ctx->worker_pids[i], &status, WNOHANG);
            if (r == ctx->worker_pids[i] || (r < 0 && errno == ECHILD))
                ctx->worker_pids[i] = 0;
            else
                alive++;
        }
        if (!alive) break;
        usleep(100000);
    }

    for (int i = 0; i < ctx->worker_cnt; i++)
        if (ctx->worker_pids && ctx->worker_pids[i] > 0)
        {
            kill(ctx->worker_pids[i], SIGKILL);
            ctx->worker_pids[i] = 0;
        }

    int status;
    while (waitpid(-1, &status, WNOHANG) > 0) { }
    log_info_sys("all worker process exited");
}

void master_cleanup(MasterCtx *ctx)
{
    if (!ctx) return;

    /* 先写日志再关 fd：旧实现顺序相反，最后一条日志必然丢失 */
    log_info_sys("master cleanup resource done");

    if (ctx->listen_fd >= 0)
    {
        close(ctx->listen_fd);
        ctx->listen_fd = -1;
    }
    if (ctx->worker_pids)
    {
        free(ctx->worker_pids);
        ctx->worker_pids = NULL;
    }
    /* 释放顺序：BST 节点引用 user_t，必须先树后链 */
    user_index_free(&ctx->user_idx);
    if (ctx->user_list_inited)
    {
        user_list_free(&ctx->user_list);
        ctx->user_list_inited = 0;
    }
    if (ctx->chinese_list_inited)
    {
        chinese_user_list_free(&ctx->chinese_user_list);
        ctx->chinese_list_inited = 0;
    }
    log_close_all();
}
