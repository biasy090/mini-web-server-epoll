#ifndef CONFIG_H
#define CONFIG_H
#include <sys/types.h>

#define SERVER_NAME_BUF_LEN  64
#define HOST_BUF_LEN         64
#define FILE_PATH_BUF_LEN    512
#define MAX_ROUTE_COUNT 128

/* 监听队列长度（master.h / epoll_server.h 曾各自定义一份，统一收敛到此处） */
#define LISTEN_BACKLOG          128

/* 配置范围（加载后统一裁剪，避免非法值进入运行时） */
#define MAX_REQUEST_BYTES_MIN   256
#define MAX_REQUEST_BYTES_MAX   65536
#define MAX_CLIENTS_MAX         65535
#define WORKER_PROCESSES_MAX    64
#define SHUTDOWN_TIMEOUT_MAX_MS 60000

/* 权限枚举 仅public/user */
typedef enum {
    ROLE_PUBLIC,
    ROLE_USER
} route_role_t;

/* 业务处理器枚举 无admin
 * HANDLER_NULL：语义为"由业务兜底层处理动态接口"（当前承载中文用户搜索），
 * 不再表示"未知处理器"；配置层允许入库，业务层必须有对应分支。 */
typedef enum {
    HANDLER_STATIC_INDEX,
    HANDLER_HELLO,
    HANDLER_SEARCH,
    HANDLER_USER_FIND,
    HANDLER_NULL,
    HANDLER_UNKNOWN
} route_handler_t;

/* 单条路由规则 */
typedef struct {
    char method[32];
    char raw_path[256];
    int is_dynamic;
    char param_name[64];
    route_handler_t handler;
    route_role_t role;
} route_rule_t;

/* 路由表容器 */
typedef struct {
    route_rule_t rules[MAX_ROUTE_COUNT];
    int rule_cnt;
} route_table_t;

/* 服务主配置 */
typedef struct server_config {
    char server_name[SERVER_NAME_BUF_LEN];
    char host[HOST_BUF_LEN];
    unsigned short port;
    char log_path[FILE_PATH_BUF_LEN];
    int max_clients;
    int worker_processes;
    int worker_shutdown_timeout_ms;
    int max_request_bytes;
    int http_keep_alive_timeout;
    char blog_root[FILE_PATH_BUF_LEN];
    char access_log_path[FILE_PATH_BUF_LEN];
    char system_log_path[FILE_PATH_BUF_LEN];
    char log_level[32];
    off_t log_max_size;
    route_table_t route_tab;
} server_config_t;

/* path 为空时回退 conf/server.conf；否则按扩展名(.json/.conf)解析指定文件，
 * 打开失败直接返回 -1（不再静默吞掉入参）。 */
int load_config(const char *path, server_config_t *config);
void print_config(const server_config_t *config);
#endif
