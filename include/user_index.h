#ifndef USER_INDEX_H
#define USER_INDEX_H
#include "user_store.h"
typedef struct user_index_node {
    user_t *user;
    struct user_index_node *left;
    struct user_index_node *right;
} user_index_node_t;
typedef struct {
    user_index_node_t *root;
    int size;
} user_index_t;
void user_index_init(user_index_t *idx);
int user_index_build_shuffle(user_index_t *idx, user_list_t *list);
user_t* user_index_find(user_index_t *idx, const char *name, int *step_out);
void user_index_print(user_index_t *idx);
void user_index_free(user_index_t *idx);
#endif

