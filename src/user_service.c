#include "user_service.h"
#include <string.h>
#include <stdlib.h>

void user_service_init(user_service_t* svc, user_list_t* ul, user_index_t* ui, chinese_user_list_t* cul)
{
    if (!svc) return;
    svc->user_list = ul;
    svc->user_index = ui;
    svc->chinese_user_list = cul;
}

user_t* user_service_find_user(user_service_t* svc, const char* username, int* step)
{
    if (!svc || !svc->user_index || !username || !step)
        return NULL;
    return user_index_find(svc->user_index, username, step);
}

chinese_user_t* user_service_search_cuser(user_service_t* svc, const char* name_key, const char* phone_key,
                                          int limit, int* result_cnt, int* total_cnt)
{
    if (!svc || !svc->chinese_user_list || !result_cnt || !total_cnt)
        return NULL;
    return chinese_user_search(svc->chinese_user_list, name_key, phone_key, limit, result_cnt, total_cnt);
}

int user_service_add_cuser(user_service_t* svc, const char* uname, const char* pwd, const char* phone)
{
    if (!svc || !svc->chinese_user_list) return -1;
    return chinese_user_add(svc->chinese_user_list, uname, pwd, phone);
}

int user_service_del_cuser(user_service_t* svc, const char* uname)
{
    if (!svc || !svc->chinese_user_list) return -1;
    return chinese_user_del(svc->chinese_user_list, uname);
}

int user_service_update_cuser(user_service_t* svc, const char* uname, const char* new_pwd, const char* new_phone)
{
    if (!svc || !svc->chinese_user_list) return -1;
    return chinese_user_update(svc->chinese_user_list, uname, new_pwd, new_phone);
}

void user_service_free_cuser_result(chinese_user_t* arr)
{
    if (arr) free(arr);
}
