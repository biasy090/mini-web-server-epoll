#include "config.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#define LINE_BUF_LEN 256
#define JSON_BUF_MAX 65536

static void remove_newline(char *text)
{
    if (text == NULL) return;
    int i = 0;
    while (text[i] != '\0')
    {
        if (text[i] == '\n' || text[i] == '\r')
        {
            text[i] = '\0';
            break;
        }
        i++;
    }
}

static void str_trim(char *s)
{
    if (!s) return;
    char *p = s;
    while (*p && isspace((unsigned char)*p)) p++;
    char *q = s + strlen(s) - 1;
    while (q >= p && isspace((unsigned char)*q)) q--;
    *(q + 1) = '\0';
    memmove(s, p, strlen(p) + 1);
}

static route_handler_t str_to_handler(const char *handler_str)
{
    if (!handler_str) return HANDLER_UNKNOWN;
    if (strcmp(handler_str, "null") == 0) return HANDLER_NULL;
    if (strcmp(handler_str, "static_index") == 0) return HANDLER_STATIC_INDEX;
    if (strcmp(handler_str, "hello") == 0) return HANDLER_HELLO;
    if (strcmp(handler_str, "search") == 0) return HANDLER_SEARCH;
    if (strcmp(handler_str, "user_find") == 0) return HANDLER_USER_FIND;
    return HANDLER_UNKNOWN;
}

static route_role_t str_to_role(const char *role_str)
{
    if (!role_str) return (route_role_t)-99;
    if (strcmp(role_str, "public") == 0) return ROLE_PUBLIC;
    if (strcmp(role_str, "user") == 0) return ROLE_USER;
    return (route_role_t)-99;
}

static int parse_path_dynamic_flag(const char *path, route_rule_t *out_rule)
{
    if (!path || !out_rule) return -1;
    memset(out_rule->param_name, 0, sizeof(out_rule->param_name));
    out_rule->is_dynamic = 0;
    const char *colon = strstr(path, ":");
    if (!colon) return 0;
    if (strstr(colon + 1, "/") != NULL)
        return -1;                                  /* 只支持末尾单个参数 */
    out_rule->is_dynamic = 1;
    snprintf(out_rule->param_name, sizeof(out_rule->param_name), "%s", colon + 1);
    return 0;
}

static int check_duplicate_route(route_table_t *tab, const char *method, const char *path)
{
    for (int i = 0; i < tab->rule_cnt; i++)
    {
        route_rule_t *r = &tab->rules[i];
        if (strcmp(r->method, method) == 0 && strcmp(r->raw_path, path) == 0)
            return 1;
    }
    return 0;
}

static int is_valid_http_method(const char *m)
{
    const char *valid[] = {"GET","POST","PUT","DELETE","HEAD","OPTIONS"};
    for (size_t i = 0; i < sizeof(valid)/sizeof(valid[0]); i++)
        if (strcmp(m, valid[i]) == 0) return 1;
    return 0;
}

/* 统一的兜底与范围校验：非法值裁剪到安全区间，避免进入运行时 */
static void apply_defaults(server_config_t *c)
{
    if (!c) return;
    if (c->server_name[0] == '\0') snprintf(c->server_name, sizeof(c->server_name), "mini_web");
    if (c->host[0] == '\0')        snprintf(c->host, sizeof(c->host), "0.0.0.0");
    if (c->port == 0) c->port = 8080;

    if (c->worker_processes <= 0) c->worker_processes = 2;
    if (c->worker_processes > WORKER_PROCESSES_MAX) c->worker_processes = WORKER_PROCESSES_MAX;

    if (c->max_clients <= 0) c->max_clients = 1024;
    if (c->max_clients > MAX_CLIENTS_MAX) c->max_clients = MAX_CLIENTS_MAX;

    if (c->worker_shutdown_timeout_ms < 0) c->worker_shutdown_timeout_ms = 0;
    if (c->worker_shutdown_timeout_ms > SHUTDOWN_TIMEOUT_MAX_MS)
        c->worker_shutdown_timeout_ms = SHUTDOWN_TIMEOUT_MAX_MS;

    if (c->max_request_bytes <= 0) c->max_request_bytes = 4096;
    if (c->max_request_bytes < MAX_REQUEST_BYTES_MIN) c->max_request_bytes = MAX_REQUEST_BYTES_MIN;
    if (c->max_request_bytes > MAX_REQUEST_BYTES_MAX) c->max_request_bytes = MAX_REQUEST_BYTES_MAX;

    if (c->http_keep_alive_timeout <= 0) c->http_keep_alive_timeout = 10;
    if (c->http_keep_alive_timeout > 3600) c->http_keep_alive_timeout = 3600;

    if (c->blog_root[0] == '\0') snprintf(c->blog_root, sizeof(c->blog_root), "./blog");
    if (c->access_log_path[0] == '\0') snprintf(c->access_log_path, sizeof(c->access_log_path), "logs/access.log");
    if (c->system_log_path[0] == '\0') snprintf(c->system_log_path, sizeof(c->system_log_path), "logs/system.log");
    if (c->log_level[0] == '\0') snprintf(c->log_level, sizeof(c->log_level), "INFO");
    if (c->log_max_size <= 0) c->log_max_size = 1048576;
}

static int load_conf_file(const char *file_path, server_config_t *config)
{
    if (config == NULL || file_path == NULL) return -1;
    memset(config, 0, sizeof(server_config_t));

    FILE *fp = fopen(file_path, "r");
    if (fp == NULL) return -1;

    char line[LINE_BUF_LEN];
    char route_method_buf[MAX_ROUTE_COUNT][32];
    char route_path_buf[MAX_ROUTE_COUNT][256];
    char route_handler_buf[MAX_ROUTE_COUNT][64];
    char route_role_buf[MAX_ROUTE_COUNT][32];
    memset(route_method_buf, 0, sizeof(route_method_buf));
    memset(route_path_buf, 0, sizeof(route_path_buf));
    memset(route_handler_buf, 0, sizeof(route_handler_buf));
    memset(route_role_buf, 0, sizeof(route_role_buf));
    int max_route_idx = 0;

    while (fgets(line, sizeof(line), fp) != NULL)
    {
        remove_newline(line);
        char *comment = strstr(line, "#");
        if (comment) *comment = '\0';

        /* 按第一个 '=' 切分：旧实现 strtok(line,"=") 会把值里的 '=' 也切掉 */
        char *eq = strchr(line, '=');
        if (eq == NULL) continue;
        *eq = '\0';
        char *key = line;
        char *value = eq + 1;
        str_trim(key);
        str_trim(value);
        if (key[0] == '\0') continue;

        if (strncmp(key, "route_", 6) == 0)
        {
            char num_buf[64] = {0}, field_buf[64] = {0};
            if (sscanf(key, "route_%63[^_]_%63s", num_buf, field_buf) != 2)
                continue;
            int rid = atoi(num_buf) - 1;
            if (rid < 0 || rid >= MAX_ROUTE_COUNT) continue;
            if (value[0] == '\0') continue;

            if (strcmp(field_buf, "method") == 0)
                snprintf(route_method_buf[rid], sizeof(route_method_buf[rid]), "%s", value);
            else if (strcmp(field_buf, "path") == 0)
                snprintf(route_path_buf[rid], sizeof(route_path_buf[rid]), "%s", value);
            else if (strcmp(field_buf, "handler") == 0)
                snprintf(route_handler_buf[rid], sizeof(route_handler_buf[rid]), "%s", value);
            else if (strcmp(field_buf, "role") == 0)
                snprintf(route_role_buf[rid], sizeof(route_role_buf[rid]), "%s", value);
            if (rid + 1 > max_route_idx) max_route_idx = rid + 1;
            continue;
        }

        if (strcmp(key, "server_name") == 0)
            snprintf(config->server_name, sizeof(config->server_name), "%s", value);
        else if (strcmp(key, "host") == 0)
            snprintf(config->host, sizeof(config->host), "%s", value);
        else if (strcmp(key, "port") == 0)
        {
            int p = atoi(value);
            if (p > 0 && p <= 65535) config->port = (unsigned short)p;
        }
        else if (strcmp(key, "log") == 0)
            snprintf(config->log_path, sizeof(config->log_path), "%s", value);
        else if (strcmp(key, "max_clients") == 0)
        {
            int tmp = atoi(value);
            config->max_clients = tmp > 0 ? tmp : 1;
        }
        else if (strcmp(key, "worker_processes") == 0)
        {
            int tmp = atoi(value);
            config->worker_processes = tmp > 0 ? tmp : 1;
        }
        else if (strcmp(key, "worker_shutdown_timeout_ms") == 0)
        {
            int tmp = atoi(value);
            config->worker_shutdown_timeout_ms = tmp > 0 ? tmp : 0;
        }
        else if (strcmp(key, "max_request_bytes") == 0)
        {
            int tmp = atoi(value);
            config->max_request_bytes = tmp > 128 ? tmp : 1024;
        }
        else if (strcmp(key, "http_keep_alive_timeout") == 0)
        {
            int t = atoi(value);
            config->http_keep_alive_timeout = t > 0 ? t : 5;
        }
        else if (strcmp(key, "blog_root") == 0)
            snprintf(config->blog_root, sizeof(config->blog_root), "%s", value);
        else if (strcmp(key, "access_log_path") == 0)
            snprintf(config->access_log_path, sizeof(config->access_log_path), "%s", value);
        else if (strcmp(key, "system_log_path") == 0)
            snprintf(config->system_log_path, sizeof(config->system_log_path), "%s", value);
        else if (strcmp(key, "log_level") == 0)
            snprintf(config->log_level, sizeof(config->log_level), "%s", value);
        else if (strcmp(key, "log_max_size") == 0)
        {
            off_t sz = atoll(value);
            config->log_max_size = sz > 0 ? sz : 1048576;
        }
    }
    fclose(fp);

    route_table_t *tab = &config->route_tab;
    tab->rule_cnt = 0;
    for (int i = 0; i < max_route_idx; i++)
    {
        if (strlen(route_method_buf[i]) == 0 || strlen(route_path_buf[i]) == 0
            || strlen(route_handler_buf[i]) == 0 || strlen(route_role_buf[i]) == 0)
            continue;

        route_rule_t r;
        memset(&r, 0, sizeof(r));
        snprintf(r.method, sizeof(r.method), "%s", route_method_buf[i]);
        snprintf(r.raw_path, sizeof(r.raw_path), "%s", route_path_buf[i]);

        if (!is_valid_http_method(r.method)) {
            printf("[CONFIG] route_%d dropped: invalid method '%s'\n", i + 1, r.method);
            continue;
        }
        if (parse_path_dynamic_flag(r.raw_path, &r) != 0) {
            printf("[CONFIG] route_%d dropped: only one trailing :param supported (%s)\n", i + 1, r.raw_path);
            continue;
        }
        /* HANDLER_NULL 是合法语义（动态接口），只有未知 handler 才丢弃 */
        r.handler = str_to_handler(route_handler_buf[i]);
        if (r.handler == HANDLER_UNKNOWN) {
            printf("[CONFIG] route_%d dropped: unknown handler '%s'\n", i + 1, route_handler_buf[i]);
            continue;
        }
        r.role = str_to_role(route_role_buf[i]);
        if ((int)r.role == -99) {
            printf("[CONFIG] route_%d dropped: unknown role '%s'\n", i + 1, route_role_buf[i]);
            continue;
        }
        if (check_duplicate_route(tab, r.method, r.raw_path)) {
            printf("[CONFIG] route_%d dropped: duplicate %s %s\n", i + 1, r.method, r.raw_path);
            continue;
        }
        tab->rules[tab->rule_cnt++] = r;
    }

    return 0;
}

/* ------------------------------ JSON 配置 ------------------------------ */

typedef struct {
    char method[32], path[256], handler[64], role[32];
} json_route_tmp_t;

static void json_skip_ws(char **pp)
{
    char *p = *pp;
    while (*p && isspace((unsigned char)*p)) p++;
    *pp = p;
}

static int json_read_string(char **pp, char *out, size_t max)
{
    char *p = *pp;
    size_t i = 0;
    if (*p != '"' || max == 0) return -1;
    p++;
    while (*p && *p != '"') {
        if (*p == '\\' && p[1]) p++;             /* 简单转义：取下一个字符 */
        if (i + 1 < max) out[i++] = *p;
        p++;
    }
    if (*p != '"') return -1;
    p++;
    out[i] = '\0';
    *pp = p;
    return 0;
}

static void json_parse_routes(char **pp, json_route_tmp_t *routes, int *cnt)
{
    char *p = *pp;
    if (*p != '[') return;
    p++;
    while (*p && *p != ']')
    {
        if (*p == '{')
        {
            p++;
            json_route_tmp_t rt;
            memset(&rt, 0, sizeof(rt));
            while (*p && *p != '}')
            {
                if (*p == '"')
                {
                    char k[64] = {0};
                    if (json_read_string(&p, k, sizeof(k)) != 0) break;
                    json_skip_ws(&p);
                    if (*p != ':') break;
                    p++;
                    json_skip_ws(&p);
                    char v[128] = {0};
                    if (json_read_string(&p, v, sizeof(v)) != 0) break;

                    /* 旧实现 if(strcmp(k,"method")) 条件写反，四个字段全错位 */
                    if (strcmp(k, "method") == 0)
                        snprintf(rt.method, sizeof(rt.method), "%s", v);
                    else if (strcmp(k, "path") == 0)
                        snprintf(rt.path, sizeof(rt.path), "%s", v);
                    else if (strcmp(k, "handler") == 0)
                        snprintf(rt.handler, sizeof(rt.handler), "%s", v);
                    else if (strcmp(k, "role") == 0)
                        snprintf(rt.role, sizeof(rt.role), "%s", v);
                }
                else p++;
            }
            if (*p == '}') p++;
            if (*cnt < MAX_ROUTE_COUNT) routes[(*cnt)++] = rt;
            continue;
        }
        p++;
    }
    if (*p == ']') p++;
    *pp = p;
}

static int load_json_file(const char *path, server_config_t *config)
{
    if (!path || !config) return -1;
    memset(config, 0, sizeof(server_config_t));

    FILE *fp = fopen(path, "r");
    if (!fp) return -1;

    fseek(fp, 0, SEEK_END);
    long fsize = ftell(fp);
    rewind(fp);
    if (fsize <= 0 || fsize > JSON_BUF_MAX) { fclose(fp); return -1; }

    char *buf = malloc((size_t)fsize + 1);
    if (!buf) { fclose(fp); return -1; }
    size_t got = fread(buf, 1, (size_t)fsize, fp);
    buf[got] = '\0';
    fclose(fp);

    json_route_tmp_t tmp_routes[MAX_ROUTE_COUNT];
    memset(tmp_routes, 0, sizeof(tmp_routes));
    int tmp_rt_cnt = 0;

    char *p = buf;
    while (*p != '\0')
    {
        json_skip_ws(&p);
        if (*p == '\0') break;
        if (*p != '"') { p++; continue; }

        char key[128] = {0};
        if (json_read_string(&p, key, sizeof(key)) != 0) break;
        json_skip_ws(&p);
        if (*p != ':') break;
        p++;
        json_skip_ws(&p);

        if (strcmp(key, "routes") == 0 && *p == '[')
        {
            json_parse_routes(&p, tmp_routes, &tmp_rt_cnt);
            continue;
        }

        char val[128] = {0};
        if (*p == '"')
        {
            if (json_read_string(&p, val, sizeof(val)) != 0) break;
        }
        else
        {
            size_t i = 0;
            while (*p && *p != ',' && *p != '}' && *p != ']' && !isspace((unsigned char)*p))
            {
                if (i + 1 < sizeof(val)) val[i++] = *p;
                p++;
            }
            val[i] = '\0';
            str_trim(val);
        }

        if (strcmp(key, "server_name") == 0)
            snprintf(config->server_name, sizeof(config->server_name), "%s", val);
        else if (strcmp(key, "host") == 0)
            snprintf(config->host, sizeof(config->host), "%s", val);
        else if (strcmp(key, "port") == 0)
        {
            int port = atoi(val);
            if (port > 0 && port <= 65535) config->port = (unsigned short)port;
        }
        else if (strcmp(key, "log") == 0)
            snprintf(config->log_path, sizeof(config->log_path), "%s", val);
        else if (strcmp(key, "max_clients") == 0)
        {
            int tmp = atoi(val);
            config->max_clients = tmp > 0 ? tmp : 1;
        }
        else if (strcmp(key, "worker_processes") == 0)
        {
            int tmp = atoi(val);
            config->worker_processes = tmp > 0 ? tmp : 1;
        }
        else if (strcmp(key, "worker_shutdown_timeout_ms") == 0)
        {
            int tmp = atoi(val);
            config->worker_shutdown_timeout_ms = tmp > 0 ? tmp : 0;
        }
        else if (strcmp(key, "max_request_bytes") == 0)
        {
            int tmp = atoi(val);
            config->max_request_bytes = tmp > 128 ? tmp : 1024;
        }
        else if (strcmp(key, "http_keep_alive_timeout") == 0)
        {
            int t = atoi(val);
            config->http_keep_alive_timeout = t > 0 ? t : 5;
        }
        else if (strcmp(key, "blog_root") == 0)
            snprintf(config->blog_root, sizeof(config->blog_root), "%s", val);
        else if (strcmp(key, "access_log_path") == 0)
            snprintf(config->access_log_path, sizeof(config->access_log_path), "%s", val);
        else if (strcmp(key, "system_log_path") == 0)
            snprintf(config->system_log_path, sizeof(config->system_log_path), "%s", val);
        else if (strcmp(key, "log_level") == 0)
            snprintf(config->log_level, sizeof(config->log_level), "%s", val);
        else if (strcmp(key, "log_max_size") == 0)
        {
            off_t sz = atoll(val);
            config->log_max_size = sz > 0 ? sz : 1048576;
        }
    }
    free(buf);

    route_table_t *tab = &config->route_tab;
    tab->rule_cnt = 0;
    for (int i = 0; i < tmp_rt_cnt; i++)
    {
        json_route_tmp_t *jt = &tmp_routes[i];
        if (strlen(jt->method) == 0 || strlen(jt->path) == 0
            || strlen(jt->handler) == 0 || strlen(jt->role) == 0)
            continue;

        route_rule_t r = {0};
        snprintf(r.method, sizeof(r.method), "%s", jt->method);
        snprintf(r.raw_path, sizeof(r.raw_path), "%s", jt->path);
        if (!is_valid_http_method(r.method)) continue;
        if (parse_path_dynamic_flag(r.raw_path, &r) != 0) continue;
        r.handler = str_to_handler(jt->handler);
        if (r.handler == HANDLER_UNKNOWN) continue;
        r.role = str_to_role(jt->role);
        if ((int)r.role == -99) continue;
        if (check_duplicate_route(tab, r.method, r.raw_path)) continue;
        tab->rules[tab->rule_cnt++] = r;
    }
    return 0;
}

int load_config(const char *path, server_config_t *config)
{
    if (config == NULL) return -1;

    char actual[FILE_PATH_BUF_LEN];
    if (path && path[0] != '\0')
        snprintf(actual, sizeof(actual), "%s", path);
    else
        snprintf(actual, sizeof(actual), "conf/server.conf");

    const char *dot = strrchr(actual, '.');
    int is_json = (dot && strcasecmp(dot, ".json") == 0);

    int ret = is_json ? load_json_file(actual, config) : load_conf_file(actual, config);
    if (ret != 0)
    {
        /* 配置路径由启动参数决定，打开失败必须让启动失败（旧实现静默换文件） */
        fprintf(stderr, "[CONFIG] failed to load config: %s\n", actual);
        return -1;
    }

    apply_defaults(config);
    printf("[CONFIG] loaded %s (%s)\n", actual, is_json ? "json" : "conf");
    return 0;
}

void print_config(const server_config_t *config)
{
    if (config == NULL) return;
    printf("===== 解析后的配置 =====\n");
    printf("server_name=%s\n", config->server_name);
    printf("host=%s port=%u\n", config->host, config->port);
    printf("log=%s max_clients=%d\n", config->log_path, config->max_clients);
    printf("worker_processes=%d shutdown_ms=%d max_req_bytes=%d\n",
           config->worker_processes,
           config->worker_shutdown_timeout_ms,
           config->max_request_bytes);
    printf("blog_root=%s\n", config->blog_root);
    printf("access_log=%s system_log=%s\n", config->access_log_path, config->system_log_path);
    printf("log_level=%s log_max_size=%lld\n", config->log_level, (long long)config->log_max_size);
    printf("==== Route Table(total:%d) ====\n", config->route_tab.rule_cnt);
    for (int i = 0; i < config->route_tab.rule_cnt; i++)
    {
        const route_rule_t *r = &config->route_tab.rules[i];
        const char *h_str;
        switch (r->handler) {
            case HANDLER_STATIC_INDEX: h_str = "static_index"; break;
            case HANDLER_HELLO: h_str = "hello"; break;
            case HANDLER_SEARCH: h_str = "search"; break;
            case HANDLER_USER_FIND: h_str = "user_find"; break;
            case HANDLER_NULL: h_str = "null"; break;
            default: h_str = "unknown";
        }
        const char *role_txt = (r->role == ROLE_PUBLIC) ? "public" : "user";
        printf("[%d] %s %s handler:%s role:%s dynamic:%d param:%s\n",
            i, r->method, r->raw_path, h_str, role_txt, r->is_dynamic, r->param_name);
    }
}
