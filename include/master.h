#ifndef MASTER_H
#define MASTER_H
#include "config.h"
#include "user_store.h"
#include "user_index.h"
#include "chinese_users.h"
#include "user_service.h" // 新增服务层头文件
#include <sys/types.h>
#include <signal.h>
#include <sys/socket.h>

typedef struct MasterCtx {
    int listen_fd;
    server_config_t cfg;
    user_list_t user_list;
    user_index_t user_idx;
    chinese_user_list_t chinese_user_list;
    user_service_t user_svc; // 新增用户服务实例
    pid_t *worker_pids;
    int worker_cnt;
    int stop_flag;
    /* 初始化标记：清理路径可能因为中途失败被调用，
     * 必须知道哪些容器真的初始化过，否则 pthread_rwlock_destroy 未初始化锁是 UB */
    int user_list_inited;
    int chinese_list_inited;
} MasterCtx;

int master_init(MasterCtx *ctx, const char *conf_path);
int master_create_listen(server_config_t *cfg);
int master_fork_workers(MasterCtx *ctx);
void master_run_loop(MasterCtx *ctx);
void master_terminate_workers(MasterCtx *ctx);
void master_cleanup(MasterCtx *ctx);
#endif
