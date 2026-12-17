#ifndef USER_SERVICE_H
#define USER_SERVICE_H
#include "user_store.h"
#include "user_index.h"
#include "chinese_users.h"

// 服务上下文，封装全部底层数据容器，对外屏蔽底层结构体
typedef struct {
    user_list_t* user_list;
    user_index_t* user_index;
    chinese_user_list_t* chinese_user_list;
} user_service_t;

// 初始化服务，绑定底层数据容器
void user_service_init(user_service_t* svc, user_list_t* ul, user_index_t* ui, chinese_user_list_t* cul);

// 普通英文用户查询
user_t* user_service_find_user(user_service_t* svc, const char* username, int* step);

/* 中文用户模糊+手机号联合查询，limit 为返回上限（<=0 用默认值）。
 * 输出实际返回条数 result_cnt 与命中总数 total_cnt。返回堆数组，调用方 free。 */
chinese_user_t* user_service_search_cuser(user_service_t* svc, const char* name_key, const char* phone_key,
                                          int limit, int* result_cnt, int* total_cnt);

// 中文用户CRUD预留接口
int user_service_add_cuser(user_service_t* svc, const char* uname, const char* pwd, const char* phone);
int user_service_del_cuser(user_service_t* svc, const char* uname);
int user_service_update_cuser(user_service_t* svc, const char* uname, const char* new_pwd, const char* new_phone);

// 统一释放查询返回的中文用户数组，避免上层漏free
void user_service_free_cuser_result(chinese_user_t* arr);

#endif
