#include "chinese_users.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>

/* 保存用的"纯字段"行结构：不带 next 指针，避免旧实现整节点 memcpy 的语义混乱 */
typedef struct {
    char username[CUSER_USERNAME_LEN];
    char password[CUSER_PWD_LEN];
    char phone[CUSER_PHONE_LEN];
} cuser_row_t;

// 内部：创建新节点
static chinese_user_t* cuser_new(const char *uname, const char *pwd, const char *phone)
{
    chinese_user_t *u = malloc(sizeof(chinese_user_t));
    if (!u) return NULL;
    memset(u, 0, sizeof(chinese_user_t));

    snprintf(u->username, sizeof(u->username), "%s", uname ? uname : "");
    snprintf(u->password, sizeof(u->password), "%s", pwd ? pwd : "");
    snprintf(u->phone, sizeof(u->phone), "%s", phone ? phone : "");
    u->next = NULL;
    return u;
}

// 内部：无锁新增，避免加载时重复加锁死锁
static int cuser_add_nolock(chinese_user_list_t *list, const char *username, const char *password, const char *phone)
{
    chinese_user_t *cur = list->head;
    while (cur) {
        if (strcmp(cur->username, username) == 0)
            return -1;
        cur = cur->next;
    }
    chinese_user_t *new_node = cuser_new(username, password, phone);
    if (!new_node) return -1;
    new_node->next = list->head;
    list->head = new_node;
    list->count++;
    return 0;
}

void chinese_user_list_init(chinese_user_list_t *list)
{
    if (!list) return;
    memset(list, 0, sizeof(chinese_user_list_t));
    pthread_rwlock_init(&list->rwlock, NULL);
}

void chinese_user_list_free(chinese_user_list_t *list)
{
    if (!list) return;
    pthread_rwlock_wrlock(&list->rwlock);
    chinese_user_t *cur = list->head;
    while (cur) {
        chinese_user_t *tmp = cur;
        cur = cur->next;
        free(tmp);
    }
    list->head = NULL;
    list->count = 0;
    pthread_rwlock_unlock(&list->rwlock);
    pthread_rwlock_destroy(&list->rwlock);
}

int chinese_user_load_from_csv(chinese_user_list_t *list, const char *csv_path)
{
    if (!list || !csv_path) return -1;
    FILE *fp = fopen(csv_path, "r");
    if (!fp) return -1;

    pthread_rwlock_wrlock(&list->rwlock);

    // 清空旧数据
    chinese_user_t *cur = list->head;
    while (cur) {
        chinese_user_t *tmp = cur;
        cur = cur->next;
        free(tmp);
    }
    list->head = NULL;
    list->count = 0;

    char line[256];
    int first = 1;
    int bad = 0, dup = 0;

    while (fgets(line, sizeof(line), fp)) {
        size_t len = strlen(line);
        while (len > 0 && (line[len-1] == '\n' || line[len-1] == '\r'))
            line[--len] = '\0';

        if (first) {
            first = 0;
            if (strncmp(line, "username", 8) == 0) continue;   /* 有表头才跳 */
        }
        if (len == 0) { bad++; continue; }

        char *p1 = strtok(line, ",");
        char *p2 = p1 ? strtok(NULL, ",") : NULL;
        char *p3 = p2 ? strtok(NULL, ",") : NULL;
        if (!p1 || !p2 || !p3) { bad++; continue; }

        char uname[CUSER_USERNAME_LEN] = {0};
        char pwd[CUSER_PWD_LEN] = {0};
        char phone[CUSER_PHONE_LEN] = {0};
        snprintf(uname, sizeof(uname), "%s", p1);
        snprintf(pwd, sizeof(pwd), "%s", p2);
        snprintf(phone, sizeof(phone), "%s", p3);
        if (uname[0] == '\0') { bad++; continue; }

        if (cuser_add_nolock(list, uname, pwd, phone) != 0) dup++;
    }

    fclose(fp);
    pthread_rwlock_unlock(&list->rwlock);

    if (bad) fprintf(stderr, "[CSV] %s: %d malformed line(s) skipped\n", csv_path, bad);
    if (dup) fprintf(stderr, "[CSV] %s: %d duplicate username(s) skipped\n", csv_path, dup);
    return 0;
}

int chinese_user_save_to_csv(chinese_user_list_t *list, const char *csv_path)
{
    if (!list || !csv_path) return -1;

    // 先拷贝数据再写文件，避免锁内IO
    pthread_rwlock_rdlock(&list->rwlock);
    int cnt = list->count;
    if (cnt <= 0) {
        pthread_rwlock_unlock(&list->rwlock);
        return -1;
    }
    cuser_row_t *rows = calloc((size_t)cnt, sizeof(cuser_row_t));
    if (!rows) {
        pthread_rwlock_unlock(&list->rwlock);
        return -1;
    }

    int i = 0;
    for (chinese_user_t *cur = list->head; cur && i < cnt; cur = cur->next, i++) {
        snprintf(rows[i].username, sizeof(rows[i].username), "%s", cur->username);
        snprintf(rows[i].password, sizeof(rows[i].password), "%s", cur->password);
        snprintf(rows[i].phone, sizeof(rows[i].phone), "%s", cur->phone);
    }
    pthread_rwlock_unlock(&list->rwlock);

    FILE *fp = fopen(csv_path, "w");
    if (!fp) { free(rows); return -1; }
    fprintf(fp, "username,password,phone\n");
    for (int k = 0; k < i; k++)
        fprintf(fp, "%s,%s,%s\n", rows[k].username, rows[k].password, rows[k].phone);
    fclose(fp);
    free(rows);
    return 0;
}

int chinese_user_add(chinese_user_list_t *list, const char *username, const char *password, const char *phone)
{
    if (!list || !username || !password || !phone) return -1;
    if (username[0] == '\0' || password[0] == '\0') return -1;

    pthread_rwlock_wrlock(&list->rwlock);
    int ret = cuser_add_nolock(list, username, password, phone);
    pthread_rwlock_unlock(&list->rwlock);
    return ret;
}

int chinese_user_del(chinese_user_list_t *list, const char *username)
{
    if (!list || !username) return -1;

    pthread_rwlock_wrlock(&list->rwlock);
    chinese_user_t *cur = list->head, *prev = NULL;
    while (cur) {
        if (strcmp(cur->username, username) == 0) {
            if (prev) prev->next = cur->next;
            else list->head = cur->next;
            free(cur);
            list->count--;
            pthread_rwlock_unlock(&list->rwlock);
            return 0;
        }
        prev = cur;
        cur = cur->next;
    }
    pthread_rwlock_unlock(&list->rwlock);
    return -1;
}

int chinese_user_update(chinese_user_list_t *list, const char *username, const char *new_pwd, const char *new_phone)
{
    if (!list || !username) return -1;

    pthread_rwlock_wrlock(&list->rwlock);
    chinese_user_t *cur = list->head;
    while (cur) {
        if (strcmp(cur->username, username) == 0) {
            if (new_pwd && new_pwd[0] != '\0')
                snprintf(cur->password, sizeof(cur->password), "%s", new_pwd);
            if (new_phone && new_phone[0] != '\0')
                snprintf(cur->phone, sizeof(cur->phone), "%s", new_phone);
            pthread_rwlock_unlock(&list->rwlock);
            return 0;
        }
        cur = cur->next;
    }
    pthread_rwlock_unlock(&list->rwlock);
    return -1;
}

/* 查询：limit 必须生效，否则一个姓氏就能拉出上千条结果（DoS + 响应爆缓冲） */
chinese_user_t* chinese_user_search(chinese_user_list_t *list, const char *name_key, const char *phone_key,
                                    int limit, int *result_cnt, int *total_cnt)
{
    if (result_cnt) *result_cnt = 0;
    if (total_cnt) *total_cnt = 0;
    if (!list || !name_key || !phone_key || !result_cnt || !total_cnt) return NULL;

    int name_mode = (name_key[0] != '\0');
    int phone_mode = (phone_key[0] != '\0');
    if (!name_mode && !phone_mode) return NULL;

    if (limit <= 0) limit = CUSER_SEARCH_DEFAULT_LIMIT;
    if (limit > CUSER_SEARCH_MAX_LIMIT) limit = CUSER_SEARCH_MAX_LIMIT;

    pthread_rwlock_rdlock(&list->rwlock);

    // 第一轮：统计总命中数（用于提示"共 N 条"）
    int total = 0;
    for (chinese_user_t *cur = list->head; cur; cur = cur->next) {
        int match = 1;
        if (name_mode && strstr(cur->username, name_key) == NULL) match = 0;
        if (phone_mode && strcmp(cur->phone, phone_key) != 0) match = 0;
        if (match) total++;
    }
    if (total == 0) {
        pthread_rwlock_unlock(&list->rwlock);
        return NULL;
    }

    int cap = (total < limit) ? total : limit;
    chinese_user_t *res = calloc((size_t)cap, sizeof(chinese_user_t));
    if (!res) {
        pthread_rwlock_unlock(&list->rwlock);
        return NULL;
    }

    // 第二轮：只拷贝上限内的字段，next 明确置空（数组元素不是链表节点）
    int idx = 0;
    for (chinese_user_t *cur = list->head; cur && idx < cap; cur = cur->next) {
        int match = 1;
        if (name_mode && strstr(cur->username, name_key) == NULL) match = 0;
        if (phone_mode && strcmp(cur->phone, phone_key) != 0) match = 0;
        if (!match) continue;

        snprintf(res[idx].username, sizeof(res[idx].username), "%s", cur->username);
        snprintf(res[idx].password, sizeof(res[idx].password), "%s", cur->password);
        snprintf(res[idx].phone, sizeof(res[idx].phone), "%s", cur->phone);
        res[idx].next = NULL;
        idx++;
    }

    pthread_rwlock_unlock(&list->rwlock);

    *result_cnt = idx;
    *total_cnt = total;
    return res;
}
