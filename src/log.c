#include "log.h"
#include <unistd.h>
#include <fcntl.h>
#include <string.h>
#include <stdio.h>
#include <sys/stat.h>
#include <sys/file.h>
#include <dirent.h>
#include <time.h>
#include <strings.h>
#include <errno.h>

#define LOG_BUF 1024

log_ctx_t g_access_log = {-1, "", 0, -1};
log_ctx_t g_system_log = {-1, "", 0, -1};
log_level_t g_min_log_level = LOG_INFO;

static int mk_log_dir(void)
{
    DIR *d = opendir("logs");
    if (d)
    {
        closedir(d);
        return 0;
    }
    return mkdir("logs", 0755);
}

/* 日志路径可能不在 ./logs 下（例如写在临时目录/自定义目录），
 * 先把父目录逐级建出来，避免 open 因 ENOENT 失败导致整个服务起不来 */
static void ensure_parent_dir(const char *path)
{
    if (!path) return;
    char buf[300];
    snprintf(buf, sizeof(buf), "%s", path);
    char *slash = strrchr(buf, '/');
    if (!slash || slash == buf) return;
    *slash = '\0';
    for (char *p = buf + 1; *p; p++)
    {
        if (*p == '/')
        {
            *p = '\0';
            mkdir(buf, 0755);
            *p = '/';
        }
    }
    mkdir(buf, 0755);
}

static off_t get_file_size(int fd)
{
    struct stat st;
    if (fstat(fd, &st) < 0) return 0;
    return st.st_size;
}

static void log_reopen(log_ctx_t *ctx)
{
    if (ctx->fd >= 0) close(ctx->fd);
    ctx->fd = open(ctx->path, O_WRONLY | O_CREAT | O_APPEND, 0644);
}

/* 轮转：多 worker 共享同一日志文件，用独立 .lock 文件 + flock 串行化。
 * 拿到锁后重新判断"是否已被别的进程轮转过/是否真的还需要轮转"，
 * 避免旧实现里"rename 覆盖备份"与"继续写旧 inode"两种丢日志场景。 */
static void log_rotate(log_ctx_t *ctx)
{
    if (!ctx || ctx->fd < 0 || ctx->max_size <= 0) return;
    if (ctx->lock_fd < 0) return;
    if (flock(ctx->lock_fd, LOCK_EX) != 0) return;

    struct stat st_fd, st_path;
    int have_fd = (fstat(ctx->fd, &st_fd) == 0);
    int have_path = (stat(ctx->path, &st_path) == 0);

    if (have_fd && have_path &&
        (st_fd.st_ino != st_path.st_ino || st_fd.st_dev != st_path.st_dev))
    {
        /* 别的进程已经轮转过，本进程仍指向旧文件：直接重开 */
        log_reopen(ctx);
        flock(ctx->lock_fd, LOCK_UN);
        return;
    }
    if (have_fd && st_fd.st_size < ctx->max_size)
    {
        flock(ctx->lock_fd, LOCK_UN);
        return;
    }

    char bak[300];
    if (snprintf(bak, sizeof(bak), "%s_1.log", ctx->path) >= (int)sizeof(bak))
    {
        flock(ctx->lock_fd, LOCK_UN);
        return;
    }
    rename(ctx->path, bak);
    log_reopen(ctx);
    flock(ctx->lock_fd, LOCK_UN);
}

static void make_lock_path(const char *path, char *out, size_t max)
{
    snprintf(out, max, "%s.lock", path);
}

int log_init_all(const char *access_path, const char *sys_path, off_t max_sz)
{
    if (!access_path || !sys_path) return -1;

    mk_log_dir();
    ensure_parent_dir(access_path);
    ensure_parent_dir(sys_path);
    memset(&g_access_log, 0, sizeof(g_access_log));
    memset(&g_system_log, 0, sizeof(g_system_log));
    g_access_log.fd = -1;
    g_access_log.lock_fd = -1;
    g_system_log.fd = -1;
    g_system_log.lock_fd = -1;

    snprintf(g_access_log.path, sizeof(g_access_log.path), "%s", access_path);
    snprintf(g_system_log.path, sizeof(g_system_log.path), "%s", sys_path);
    g_access_log.max_size = max_sz;
    g_system_log.max_size = max_sz;

    char lock_path[300];
    make_lock_path(g_access_log.path, lock_path, sizeof(lock_path));
    g_access_log.lock_fd = open(lock_path, O_RDWR | O_CREAT, 0644);
    make_lock_path(g_system_log.path, lock_path, sizeof(lock_path));
    g_system_log.lock_fd = open(lock_path, O_RDWR | O_CREAT, 0644);

    g_access_log.fd = open(g_access_log.path, O_WRONLY | O_CREAT | O_APPEND, 0644);
    g_system_log.fd = open(g_system_log.path, O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (g_access_log.fd < 0 || g_system_log.fd < 0)
    {
        log_close_all();
        return -1;
    }
    return 0;
}

void log_set_level(const char *level_str)
{
    if (!level_str) return;
    if (strcasecmp(level_str, "DEBUG") == 0) g_min_log_level = LOG_DEBUG;
    else if (strcasecmp(level_str, "INFO") == 0) g_min_log_level = LOG_INFO;
    else if (strcasecmp(level_str, "WARNING") == 0) g_min_log_level = LOG_WARN;
    else if (strcasecmp(level_str, "ERROR") == 0) g_min_log_level = LOG_ERROR;
}

static void log_write(log_ctx_t *ctx, const char *level_tag, const char *msg)
{
    if (!ctx || ctx->fd < 0 || !msg) return;
    if (ctx->max_size > 0 && get_file_size(ctx->fd) >= ctx->max_size)
        log_rotate(ctx);

    char buf[LOG_BUF];
    time_t now = time(NULL);
    struct tm tm_now;
    localtime_r(&now, &tm_now);
    int n = snprintf(buf, sizeof(buf), "[%04d-%02d-%02d %02d:%02d:%02d] %s %s\n",
        tm_now.tm_year + 1900, tm_now.tm_mon + 1, tm_now.tm_mday,
        tm_now.tm_hour, tm_now.tm_min, tm_now.tm_sec, level_tag, msg);
    if (n < 0) return;
    if (n >= (int)sizeof(buf)) n = (int)sizeof(buf) - 1;
    ssize_t w = write(ctx->fd, buf, (size_t)n);
    (void)w;
}

void log_debug(const char *msg)
{
    if (g_min_log_level > LOG_DEBUG) return;
    log_write(&g_system_log, "[DEBUG]", msg);
}

void log_info_sys(const char *msg)
{
    if (g_min_log_level > LOG_INFO) return;
    log_write(&g_system_log, "[INFO]", msg);
}

void log_warn(const char *msg)
{
    if (g_min_log_level > LOG_WARN) return;
    log_write(&g_system_log, "[WARNING]", msg);
}

void log_error_sys(const char *msg)
{
    log_write(&g_system_log, "[ERROR]", msg);
}

void log_access(int pid, int client_fd, const char *ip, const char *method, const char *uri,
                int status, long cost_us, long body_len, int keep_alive)
{
    if (g_access_log.fd < 0) return;
    if (g_access_log.max_size > 0 && get_file_size(g_access_log.fd) >= g_access_log.max_size)
        log_rotate(&g_access_log);

    char buf[LOG_BUF];
    time_t now = time(NULL);
    struct tm tm_now;
    localtime_r(&now, &tm_now);
    const char *conn = keep_alive ? "keep-alive" : "close";
    int n = snprintf(buf, sizeof(buf),
        "[%04d-%02d-%02d %02d:%02d:%02d] pid:%d fd:%d ip:%s method:%s uri:%s status:%d cost_us:%ld body_len:%ld conn:%s\n",
        tm_now.tm_year + 1900, tm_now.tm_mon + 1, tm_now.tm_mday,
        tm_now.tm_hour, tm_now.tm_min, tm_now.tm_sec,
        pid, client_fd, ip ? ip : "-", method ? method : "-", uri ? uri : "-",
        status, cost_us, body_len, conn);
    if (n < 0) return;
    if (n >= (int)sizeof(buf)) n = (int)sizeof(buf) - 1;
    ssize_t w = write(g_access_log.fd, buf, (size_t)n);
    (void)w;
}

void log_close_all(void)
{
    if (g_access_log.fd >= 0) { close(g_access_log.fd); g_access_log.fd = -1; }
    if (g_system_log.fd >= 0) { close(g_system_log.fd); g_system_log.fd = -1; }
    if (g_access_log.lock_fd >= 0) { close(g_access_log.lock_fd); g_access_log.lock_fd = -1; }
    if (g_system_log.lock_fd >= 0) { close(g_system_log.lock_fd); g_system_log.lock_fd = -1; }
}
