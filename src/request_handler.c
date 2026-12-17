#include "request_handler.h"
#include "http_parser.h"
#include "serialize_util.h"   
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <strings.h>
#include <limits.h>

#define SEARCH_BODY_MAX 2048

/* 带饱和判断的追加：snprintf 返回"本应写入的长度"，旧代码直接 off += 返回值，
 * 结果集变大后 sizeof(body)-off 变成巨大 size_t → 栈溢出。这里统一走饱和处理。 */
static int buf_append(char *buf, size_t cap, size_t *off, const char *fmt, ...)
{
    if (!buf || !off || *off >= cap) return -1;
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf + *off, cap - *off, fmt, ap);
    va_end(ap);
    if (n < 0) return -1;
    if ((size_t)n >= cap - *off) { *off = cap - 1; return -1; }
    *off += (size_t)n;
    return 0;
}

/* 仅做"明显越界"的快速拦截；真正的边界由 realpath + 根目录前缀校验保证 */
static int path_is_unsafe(const char *path)
{
    if (!path || *path == '\0') return 1;
    if (strstr(path, "..")) return 1;
    if (strchr(path, '\\')) return 1;
    for (const char *p = path; *p; p++)
        if ((unsigned char)*p < 0x20 || (unsigned char)*p == 0x7f) return 1;
    return 0;
}

/* 把相对路径解析到 blog_root 之下：
 *   0 成功（out 为真实绝对路径）；-1 500；-2 403（逃出根目录）；-3 404（不存在） */
static int resolve_under_root(const server_config_t *cfg, const char *rel, char *out, size_t out_max)
{
    char root[PATH_MAX];
    char joined[PATH_MAX];
    char resolved[PATH_MAX];

    if (!cfg || !rel || !out || out_max == 0) return -1;
    if (realpath(cfg->blog_root, root) == NULL) return -1;
    if (snprintf(joined, sizeof(joined), "%s/%s", root, rel) >= (int)sizeof(joined)) return -3;
    if (realpath(joined, resolved) == NULL) return -3;

    size_t rl = strlen(root);
    if (strncmp(resolved, root, rl) != 0 || resolved[rl] != '/') return -2;
    if (rl + 1 >= out_max) return -1;
    snprintf(out, out_max, "%s", resolved);
    return 0;
}

static void serve_static(const server_config_t *cfg, const char *rel, const char *uri,
                         int keep_alive, HttpResponsePackage *pkg)
{
    char real[PATH_MAX];
    int r = resolve_under_root(cfg, rel, real, sizeof(real));
    if (r == -1) { http_make_response(HTTP_SERVER_ERR, uri, keep_alive, NULL, pkg); return; }
    if (r == -2) { http_make_response(HTTP_FORBIDDEN, uri, keep_alive, NULL, pkg); return; }
    if (r == -3) { http_make_response(HTTP_NOT_FOUND, uri, keep_alive, NULL, pkg); return; }

    int st = http_make_static_file_resp(pkg, real, keep_alive);
    if (st == -2)      http_make_response(HTTP_FORBIDDEN, uri, keep_alive, NULL, pkg);
    else if (st == -3) http_make_response(HTTP_NOT_FOUND, uri, keep_alive, NULL, pkg);
    else if (st == -1) http_make_response(HTTP_SERVER_ERR, uri, keep_alive, NULL, pkg);
}

/* 解析 application/x-www-form-urlencoded；返回 0 成功，-1 解码非法 */
static int parse_form(const char *body, int body_len, char *uname, size_t uname_max,
                      char *phone, size_t phone_max)
{
    if (!uname || !phone) return -1;
    memset(uname, 0, uname_max);
    memset(phone, 0, phone_max);
    if (!body || body_len <= 0) return 0;

    char tmp[1024];
    if (body_len >= (int)sizeof(tmp)) return -1;
    memcpy(tmp, body, (size_t)body_len);
    tmp[body_len] = '\0';

    /* 去掉 CR/LF，避免分块传输残留影响字段 */
    char *r = tmp, *w = tmp;
    for (; *r; r++) if (*r != '\r' && *r != '\n') *w++ = *r;
    *w = '\0';

    char *save = NULL;
    for (char *pair = strtok_r(tmp, "&", &save); pair; pair = strtok_r(NULL, "&", &save))
    {
        char *eq = strchr(pair, '=');
        if (!eq) continue;
        *eq = '\0';
        char vdec[256];
        if (url_decode_strict(eq + 1, vdec, sizeof(vdec), 1) != 0) return -1;
        if (strcmp(pair, "username") == 0) snprintf(uname, uname_max, "%s", vdec);
        else if (strcmp(pair, "phone") == 0) snprintf(phone, phone_max, "%s", vdec);
    }
    return 0;
}

static int route_match_dynamic(route_rule_t *r, const char *path, char *out, size_t max)
{
    if (!r || !r->is_dynamic) return 0;
    memset(out, 0, max);
    const char *colon = strchr(r->raw_path, ':');
    if (!colon) return 0;
    size_t plen = (size_t)(colon - r->raw_path);
    if (strncmp(path, r->raw_path, plen) != 0) return 0;
    const char *p = path + plen;
    if (*p == '\0') return 0;
    size_t len = strcspn(p, "/? ");
    if (len == 0) return 0;
    if (len >= max) len = max - 1;
    memcpy(out, p, len);
    out[len] = '\0';
    return 1;
}

static int method_matches(const route_rule_t *r, const char *method)
{
    if (strcmp(r->method, method) == 0) return 1;
    /* HEAD 复用 GET 路由，响应体由网络层裁掉 */
    if (strcmp(method, "HEAD") == 0 && strcmp(r->method, "GET") == 0) return 1;
    return 0;
}

static route_rule_t* find_matched_route(server_config_t *cfg, HttpRequest *req,
                                        const char *path, char *param, size_t pmax)
{
    route_table_t *tab = &cfg->route_tab;
    for (int i = 0; i < tab->rule_cnt; i++)
    {
        route_rule_t *r = &tab->rules[i];
        if (r->is_dynamic) continue;
        if (method_matches(r, req->method) && strcmp(r->raw_path, path) == 0)
            return r;
    }
    for (int i = 0; i < tab->rule_cnt; i++)
    {
        route_rule_t *r = &tab->rules[i];
        if (!r->is_dynamic) continue;
        if (method_matches(r, req->method) && route_match_dynamic(r, path, param, pmax))
            return r;
    }
    return NULL;
}

/* 收集同路径的其它方法，拼成 Allow 头（去重） */
static int collect_allow(route_table_t *tab, const char *path, char *buf, size_t bmax)
{
    char seen[8][32];
    int seen_cnt = 0;
    size_t off = 0;
    if (!tab || !path || !buf || bmax == 0) return 0;
    buf[0] = '\0';

    for (int i = 0; i < tab->rule_cnt; i++)
    {
        route_rule_t *r = &tab->rules[i];
        int hit = 0;
        if (r->is_dynamic)
        {
            const char *colon = strchr(r->raw_path, ':');
            if (colon && strncmp(path, r->raw_path, (size_t)(colon - r->raw_path)) == 0) hit = 1;
        }
        else if (strcmp(r->raw_path, path) == 0) hit = 1;
        if (!hit) continue;

        int dup = 0;
        for (int k = 0; k < seen_cnt; k++)
            if (strcmp(seen[k], r->method) == 0) { dup = 1; break; }
        if (dup) continue;
        if (seen_cnt < (int)(sizeof(seen)/sizeof(seen[0])))
            snprintf(seen[seen_cnt++], sizeof(seen[0]), "%s", r->method);

        int n = snprintf(buf + off, bmax - off, "%s%s", off ? ", " : "", r->method);
        if (n < 0 || (size_t)n >= bmax - off) break;
        off += (size_t)n;
    }
    return off > 0;
}

/* 0 通过 / 1 无凭证 / 2 凭证错误 */
static int auth_check(route_rule_t *rule, HttpRequest *req, user_service_t *svc)
{
    if (rule->role == ROLE_PUBLIC) return 0;
    char usr[32] = {0}, pwd[32] = {0};
    if (parse_basic_auth(req, usr, pwd) != 0) return 1;
    int step = 0;
    user_t *u = user_service_find_user(svc, usr, &step);
    if (!u) return 2;
    if (strcmp(u->password, pwd) != 0) return 2;
    return 0;
}

/* 中文用户搜索：真正的实现（HANDLER_NULL 路由与未注册路由的兜底都走这里） */
static void handle_cuser_search(HttpRequest *req, user_service_t *svc, HttpResponsePackage *pkg)
{
    if (strcmp(req->method, "POST") != 0 || strcmp(req->path, "/api/chinese_user/search") != 0)
    {
        http_make_response(HTTP_NOT_FOUND, req->uri, req->keep_alive, NULL, pkg);
        return;
    }
    /* 请求由网络层按 Content-Length 收满，这里再确认一次语义 */
    if (!req->has_content_length || req->content_length < 0 || req->body_len != req->content_length)
    {
        http_make_response(HTTP_BAD_REQUEST, req->uri, req->keep_alive, NULL, pkg);
        return;
    }

    const char *ct = http_get_header(req, "Content-Type");
    if (!ct)
    {
        http_make_response(HTTP_UNSUPPORTED_MEDIA, req->uri, req->keep_alive, NULL, pkg);
        return;
    }
    {
        char pure[128];
        size_t total = strlen(ct);
        const char *semi = strchr(ct, ';');
        if (semi) total = (size_t)(semi - ct);
        if (total >= sizeof(pure)) total = sizeof(pure) - 1;
        memcpy(pure, ct, total);
        pure[total] = '\0';
        char *p = pure;
        while (*p == ' ' || *p == '\t') p++;
        char *e = p + strlen(p);
        while (e > p && (e[-1] == ' ' || e[-1] == '\t')) *--e = '\0';
        if (strcasecmp(p, "application/x-www-form-urlencoded") != 0)
        {
            http_make_response(HTTP_UNSUPPORTED_MEDIA, req->uri, req->keep_alive, NULL, pkg);
            return;
        }
    }

    char name[64] = {0}, phone[CUSER_PHONE_LEN] = {0};
    if (parse_form(req->body, req->body_len, name, sizeof(name), phone, sizeof(phone)) != 0)
    {
        http_make_response(HTTP_BAD_REQUEST, req->uri, req->keep_alive, NULL, pkg);
        return;
    }
    if (name[0] == '\0' && phone[0] == '\0')
    {
        http_make_response(HTTP_BAD_REQUEST, req->uri, req->keep_alive, NULL, pkg);
        return;
    }

    int cnt = 0, total = 0;
    chinese_user_t *arr = user_service_search_cuser(svc, name, phone,
                                                    CUSER_SEARCH_DEFAULT_LIMIT, &cnt, &total);
    char body[SEARCH_BODY_MAX];
    size_t off = 0;
    body[0] = '\0';
    if (!arr || cnt <= 0)
    {
        buf_append(body, sizeof(body), &off, "未查询到匹配用户");
    }
    else
    {
        buf_append(body, sizeof(body), &off, "共%d条匹配，显示前%d条\n", total, cnt);
        for (int i = 0; i < cnt; i++)
        {
            char mp[32];
            serialize_mask_phone(mp, sizeof(mp), arr[i].phone);
            /* 响应体不再输出密码字段 */
            buf_append(body, sizeof(body), &off, "用户名:%s 手机号:%s\n", arr[i].username, mp);
        }
    }
    user_service_free_cuser_result(arr);

    http_make_body(pkg, HTTP_OK, "text/plain; charset=utf-8", body, (int)strlen(body), req->keep_alive);
}

static void handle_user_find(HttpRequest *req, user_service_t *svc, const char *username,
                             HttpResponsePackage *pkg)
{
    int step = 0;
    user_t *u = user_service_find_user(svc, username, &step);
    if (!u)
    {
        http_make_response(HTTP_NOT_FOUND, req->uri, req->keep_alive, NULL, pkg);
        return;
    }
    char mp[32];
    serialize_mask_phone(mp, sizeof(mp), u->phone);
    char body[160];
    int bl = snprintf(body, sizeof(body), "User:%s Phone:%s", u->username, mp);
    if (bl < 0 || bl >= (int)sizeof(body))
    {
        http_make_response(HTTP_SERVER_ERR, req->uri, req->keep_alive, NULL, pkg);
        return;
    }
    http_make_body(pkg, HTTP_OK, "text/plain; charset=utf-8", body, bl, req->keep_alive);
}

static void handle_hello(HttpRequest *req, HttpResponsePackage *pkg)
{
    const char txt[] = "Hello, Web!\n";
    http_make_plain_200(pkg, txt, (int)strlen(txt), req->keep_alive);
}

int route_dispatch(HttpRequest *req, user_service_t *svc, server_config_t *cfg,
                   http_status_code_t pre_err, HttpResponsePackage *out_pkg)
{
    if (!req || !svc || !cfg || !out_pkg) return -1;

    /* 解析失败/超长等前置错误：连接不可信，强制关闭 */
    if (pre_err != HTTP_OK)
    {
        http_make_response(pre_err, req->uri, 0, NULL, out_pkg);
        return 0;
    }

    char decoded[HTTP_URI_BUF];
    if (http_path_decode(req->path, decoded, sizeof(decoded)) != 0)
    {
        http_make_response(HTTP_BAD_REQUEST, req->uri, req->keep_alive, NULL, out_pkg);
        return 0;
    }
    if (path_is_unsafe(decoded))
    {
        http_make_response(HTTP_FORBIDDEN, req->uri, req->keep_alive, NULL, out_pkg);
        return 0;
    }

    /* OPTIONS：只回 Allow，不进入业务 */
    if (strcmp(req->method, "OPTIONS") == 0)
    {
        char allow[256];
        if (collect_allow(&cfg->route_tab, decoded, allow, sizeof(allow)))
            http_make_options(out_pkg, allow, req->keep_alive);
        else
            http_make_response(HTTP_NOT_FOUND, req->uri, req->keep_alive, NULL, out_pkg);
        return 0;
    }

    char path_param[64] = {0};
    route_rule_t *match = find_matched_route(cfg, req, decoded, path_param, sizeof(path_param));

    if (!match)
    {
        char allow[256];
        if (collect_allow(&cfg->route_tab, decoded, allow, sizeof(allow)))
        {
            http_make_response(HTTP_METHOD_NOT_ALLOWED, req->uri, req->keep_alive, allow, out_pkg);
            return 0;
        }
        /* 兼容 route_5 未注册/被删除的配置：动态接口仍可用 */
        if (strcmp(req->method, "POST") == 0 && strcmp(decoded, "/api/chinese_user/search") == 0)
        {
            handle_cuser_search(req, svc, out_pkg);
            return 0;
        }
        if (strncmp(decoded, "/blog/", 6) == 0)
        {
            serve_static(cfg, decoded + 6, req->uri, req->keep_alive, out_pkg);
            return 0;
        }
        http_make_response(HTTP_NOT_FOUND, req->uri, req->keep_alive, NULL, out_pkg);
        return 0;
    }

    if (auth_check(match, req, svc) != 0)
    {
        http_make_response(HTTP_UNAUTHORIZED, req->uri, req->keep_alive, NULL, out_pkg);
        return 0;
    }

    switch (match->handler)
    {
        case HANDLER_STATIC_INDEX:
            serve_static(cfg, "index.html", req->uri, req->keep_alive, out_pkg);
            break;
        case HANDLER_HELLO:
            handle_hello(req, out_pkg);
            break;
        case HANDLER_SEARCH:
            serve_static(cfg, "search.html", req->uri, req->keep_alive, out_pkg);
            break;
        case HANDLER_USER_FIND:
            handle_user_find(req, svc, path_param, out_pkg);
            break;
        case HANDLER_NULL:
            /* 配置里 handler=null 的语义：交给动态接口实现处理 */
            handle_cuser_search(req, svc, out_pkg);
            break;
        default:
            http_make_response(HTTP_SERVER_ERR, req->uri, req->keep_alive, NULL, out_pkg);
            break;
    }
    return 0;
}
