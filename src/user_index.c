#include "user_index.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <time.h>

static user_index_node_t* new_node(user_t *u)
{
    if (!u) return NULL;
    user_index_node_t *n = malloc(sizeof(user_index_node_t));
    if (!n) return NULL;
    n->user = u;
    n->left = n->right = NULL;
    return n;
}

/* 迭代插入：旧实现用递归，BST 退化时 10 万层递归会直接爆栈 */
static int bst_ins(user_index_t *idx, user_t *u)
{
    user_index_node_t *n = new_node(u);
    if (!n) return -1;
    if (!idx->root) { idx->root = n; return 0; }

    user_index_node_t *cur = idx->root;
    for (;;)
    {
        int cmp = strcmp(u->username, cur->user->username);
        if (cmp == 0) { free(n); return -1; }
        if (cmp < 0)
        {
            if (!cur->left) { cur->left = n; return 0; }
            cur = cur->left;
        }
        else
        {
            if (!cur->right) { cur->right = n; return 0; }
            cur = cur->right;
        }
    }
}

static void shuffle(user_t **arr, int len)
{
    for (int i = len - 1; i > 0; i--) {
        int r = rand() % (i + 1);
        user_t *tmp = arr[i];
        arr[i] = arr[r];
        arr[r] = tmp;
    }
}

void user_index_init(user_index_t *idx)
{
    if (!idx) return;
    idx->root = NULL;
    idx->size = 0;
}

int user_index_build_shuffle(user_index_t *idx, user_list_t *l)
{
    if (!idx || !l) return -1;
    user_index_init(idx);
    if (l->count <= 0) return 0;

    user_t **arr = malloc(sizeof(user_t *) * (size_t)l->count);
    if (!arr) return -1;
    user_t *p = l->head;
    int pos = 0;
    while (p && pos < l->count) {
        arr[pos++] = p;
        p = p->next;
    }

    /* 只播一次种：旧实现每次调用 srand(time(NULL))，同秒同种子 */
    srand((unsigned int)time(NULL));
    shuffle(arr, pos);

    for (int i = 0; i < pos; i++) {
        if (bst_ins(idx, arr[i]) == 0) idx->size++;
    }
    free(arr);
    return 0;
}

user_t* user_index_find(user_index_t *idx, const char *n, int *step)
{
    if (step) *step = 0;
    if (!idx || !n) return NULL;
    user_index_node_t *cur = idx->root;
    while (cur) {
        if (step) (*step)++;
        int cmp = strcmp(n, cur->user->username);
        if (cmp == 0) return cur->user;
        else if (cmp < 0) cur = cur->left;
        else cur = cur->right;
    }
    return NULL;
}

static void inorder(user_index_node_t *n)
{
    if (!n) return;
    inorder(n->left);
    printf("%s ", n->user->username);
    inorder(n->right);
}

void user_index_print(user_index_t *idx)
{
    if (!idx) return;
    printf("BST sort(total:%d): ", idx->size);
    inorder(idx->root);
    printf("\n");
}

static void free_n(user_index_node_t *n)
{
    if (!n) return;
    free_n(n->left);
    free_n(n->right);
    free(n);
}

void user_index_free(user_index_t *idx)
{
    if (!idx) return;
    free_n(idx->root);
    idx->root = NULL;
    idx->size = 0;
}
