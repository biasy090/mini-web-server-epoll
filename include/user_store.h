#ifndef USER_STORE_H
#define USER_STORE_H
typedef struct user {
    char username[32];
    char password[32];
    char phone[16];
    struct user *next;
} user_t;
typedef struct {
    user_t *head;
    int count;
} user_list_t;
void user_list_init(user_list_t *list);
int user_load_from_csv(user_list_t *list, const char *csv_path);
int user_save_to_csv(user_list_t *list, const char *csv_path);
user_t* user_find(user_list_t *list, const char *name, int *step_out);
int user_add(user_list_t *list, const char *name, const char *pwd, const char *phone);
int user_del(user_list_t *list, const char *name);
void user_list_print(user_list_t *list);
void user_list_free(user_list_t *list);
#endif

