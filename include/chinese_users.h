#ifndef CHINESE_USERS_H
#define CHINESE_USERS_H
#include <pthread.h>
#include <stddef.h>

#define CUSER_USERNAME_LEN 64
#define CUSER_PWD_LEN 32
#define CUSER_PHONE_LEN 16

/* 搜索结果默认条数与硬上限：接口必须限流，否则模糊查询是 DoS 面 */
#define CUSER_SEARCH_DEFAULT_LIMIT 20
#define CUSER_SEARCH_MAX_LIMIT     100

// 链表节点
typedef struct chinese_user {
    char username[CUSER_USERNAME_LEN];
    char password[CUSER_PWD_LEN];
    char phone[CUSER_PHONE_LEN];
    struct chinese_user *next;
} chinese_user_t;

// 链表头 + 读写锁
typedef struct {
    chinese_user_t *head;
    int count;
    pthread_rwlock_t rwlock;
} chinese_user_list_t;

// 初始化链表
void chinese_user_list_init(chinese_user_list_t *list);
// 从CSV加载数据
int chinese_user_load_from_csv(chinese_user_list_t *list, const char *csv_path);
// 保存数据到CSV
int chinese_user_save_to_csv(chinese_user_list_t *list, const char *csv_path);
// 新增用户
int chinese_user_add(chinese_user_list_t *list, const char *username, const char *password, const char *phone);
// 删除用户
int chinese_user_del(chinese_user_list_t *list, const char *username);
// 更新用户信息
int chinese_user_update(chinese_user_list_t *list, const char *username, const char *new_pwd, const char *new_phone);
/* 查询：用户名模糊 + 手机号精确（AND 语义）。
 * limit：最多返回条数（<=0 用默认 20，>100 截断到 100）。
 * result_cnt：实际返回条数；total_cnt：命中总条数（可能大于 result_cnt）。
 * 返回堆分配数组，调用方 free；无命中返回 NULL。 */
chinese_user_t* chinese_user_search(chinese_user_list_t *list, const char *name_key, const char *phone_key,
                                    int limit, int *result_cnt, int *total_cnt);
// 释放链表全部资源
void chinese_user_list_free(chinese_user_list_t *list);

#endif
