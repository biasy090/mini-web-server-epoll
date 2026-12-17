#ifndef LOG_H
#define LOG_H
#include <stddef.h>
#include <sys/types.h>
// 日志等级定义
typedef enum {
    LOG_DEBUG = 0,
    LOG_INFO = 1,
    LOG_WARN = 2,
    LOG_ERROR = 3
} log_level_t;
// 两套日志上下文
typedef struct {
    int fd;
    char path[256];
    off_t max_size;
    int lock_fd;   /* 轮转锁文件 fd，跨进程互斥（多 worker 共用同一日志文件） */
} log_ctx_t;
extern log_ctx_t g_access_log;
extern log_ctx_t g_system_log;
extern log_level_t g_min_log_level;

// 日志初始化：自动创建logs目录，初始化两套日志
int log_init_all(const char *access_path, const char *sys_path, off_t max_sz);
void log_set_level(const char *level_str);

// 系统日志分级输出
void log_debug(const char *msg);
void log_info_sys(const char *msg);
void log_warn(const char *msg);
void log_error_sys(const char *msg);

// 访问日志单条记录（cost 单位为微秒）
void log_access(int pid, int client_fd, const char *ip, const char *method, const char *uri, int status, long cost_us, long body_len, int keep_alive);

// 释放所有日志fd
void log_close_all(void);
#endif
