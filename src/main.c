#include "master.h"
#include <stdio.h>
#include <stdlib.h>

int main(int argc, char **argv)
{
    // 命令行参数校验：仅允许 ./程序 conf路径
    if (argc != 2)
    {
        printf("Usage: %s conf/server.conf\n", argv[0]);
        return 1;
    }
    // 关闭 stdout 全缓冲：启动期输出（配置打印/致命错误）重定向到文件时也能立刻看到，
    // 便于排障时判断"卡在哪一步"
    setvbuf(stdout, NULL, _IONBF, 0);
    setvbuf(stderr, NULL, _IONBF, 0);

    MasterCtx ctx;
    // 初始化全部Master资源
    if (master_init(&ctx, argv[1]) != 0)
    {
        master_cleanup(&ctx);
        return 1;
    }
    // 批量创建Worker子进程（全失败视为启动失败，不再空转）
    if (master_fork_workers(&ctx) != 0)
    {
        fprintf(stderr, "[FATAL] no worker started\n");
        master_terminate_workers(&ctx);
        master_cleanup(&ctx);
        return 1;
    }
    // Master阻塞等待退出信号
    master_run_loop(&ctx);
    // 通知并等待所有Worker退出
    master_terminate_workers(&ctx);
    // 统一释放所有内存、fd
    master_cleanup(&ctx);
    printf("[Master] all resource released, program exit\n");
    return 0;
}
