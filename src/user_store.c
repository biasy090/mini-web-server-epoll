#include "user_store.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

void user_list_init(user_list_t *l)
{
    if (!l) return;
    l->head = NULL;
    l->count = 0;
}

static void strip_eol(char *s)
{
    if (!s) return;
    size_t n = strlen(s);
    while (n > 0 && (s[n-1] == '\n' || s[n-1] == '\r'))
        s[--n] = '\0';
}

static user_t* new_u(const char *n, const char *p, const char *ph)
{
    user_t *u = malloc(sizeof(user_t));
    if (!u) return NULL;
    memset(u, 0, sizeof(*u));
    /* 旧实现 strncpy 不保证 '\0'，源串偏长时后续 strcmp 会越界读 */
    snprintf(u->username, sizeof(u->username), "%s", n ? n : "");
    snprintf(u->password, sizeof(u->password), "%s", p ? p : "");
    snprintf(u->phone, sizeof(u->phone), "%s", ph ? ph : "");
    u->next = NULL;
    return u;
}

int user_add(user_list_t *l, const char *n, const char *p, const char *ph)
{
    if (!l || !n) return -1;
    int s;
    if (user_find(l, n, &s)) return -1;
    user_t *u = new_u(n, p, ph);
    if (!u) return -1;
    u->next = l->head;
    l->head = u;
    l->count++;
    return 0;
}

user_t* user_find(user_list_t *l, const char *n, int *step)
{
    if (step) *step = 0;
    if (!l || !n) return NULL;
    user_t *p = l->head;
    while (p) {
        if (step) (*step)++;
        if (strcmp(p->username, n) == 0) return p;
        p = p->next;
    }
    return NULL;
}

int user_del(user_list_t *l, const char *n)
{
    if (!l || !n) return -1;
    user_t *p = l->head, *pre = NULL;
    while (p) {
        if (strcmp(p->username, n) == 0) {
            if (!pre) l->head = p->next;
            else pre->next = p->next;
            free(p);
            l->count--;
            return 0;
        }
        pre = p;
        p = p->next;
    }
    return -1;
}

void user_list_print(user_list_t *l)
{
    if (!l) return;
    user_t *p = l->head;
    printf("==== List(total:%d) ====\n", l->count);
    while (p) {
        printf("%s,%s,%s\n", p->username, p->password, p->phone);
        p = p->next;
    }
}

void user_list_free(user_list_t *l)
{
    if (!l) return;
    user_t *p = l->head, *t;
    while (p) {
        t = p;
        p = p->next;
        free(t);
    }
    l->head = NULL;
    l->count = 0;
}

/* CSV 加载：每一列都判空，坏行跳过并告警，绝不拿 NULL 去 strncpy
 * （旧实现任何一行少一列都会启动段错误） */
int user_load_from_csv(user_list_t *l, const char *path)
{
    if (!l || !path) return -1;
    FILE *fp = fopen(path, "r");
    if (!fp) return -1;

    char line[256];
    int first = 1;
    int bad = 0, dup = 0;

    while (fgets(line, sizeof(line), fp)) {
        strip_eol(line);
        if (first) {
            first = 0;
            if (strncmp(line, "username", 8) == 0) continue;   /* 有表头才跳过 */
        }
        if (line[0] == '\0') { bad++; continue; }

        char *p1 = strtok(line, ",");
        char *p2 = p1 ? strtok(NULL, ",") : NULL;
        char *p3 = p2 ? strtok(NULL, ",") : NULL;
        if (!p1 || !p2 || !p3) { bad++; continue; }

        char n[32], pw[32], ph[16];
        snprintf(n, sizeof(n), "%s", p1);
        snprintf(pw, sizeof(pw), "%s", p2);
        snprintf(ph, sizeof(ph), "%s", p3);
        if (n[0] == '\0') { bad++; continue; }

        if (user_add(l, n, pw, ph) != 0) dup++;
    }
    fclose(fp);

    if (bad) fprintf(stderr, "[CSV] %s: %d malformed line(s) skipped\n", path, bad);
    if (dup) fprintf(stderr, "[CSV] %s: %d duplicate username(s) skipped\n", path, dup);
    return 0;
}

int user_save_to_csv(user_list_t *l, const char *path)
{
    if (!l || !path) return -1;
    FILE *fp = fopen(path, "w");
    if (!fp) return -1;
    fprintf(fp, "username,password,phone\n");
    user_t *p = l->head;
    while (p) {
        fprintf(fp, "%s,%s,%s\n", p->username, p->password, p->phone);
        p = p->next;
    }
    fclose(fp);
    return 0;
}
