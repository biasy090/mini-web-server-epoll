#ifndef EPOLL_SERVER_H
#define EPOLL_SERVER_H
#include "config.h"
#include "user_service.h"

/* 每 worker 一个事件循环；连接、收发、超时、连接上限全部在实现内部管理。
 * 返回值：0 正常退出，-1 初始化失败。 */
int worker_epoll_run(int listen_fd, server_config_t *cfg, user_service_t *svc);
#endif
