#include "http_parser.h"
#include <string.h>
#include <stdio.h>
#include <strings.h>
#include <stdlib.h>
#include <limits.h>

const char b64_table[] =
"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

static int b64_char_val(char c)
{
    if(c >= 'A' && c <= 'Z') return c - 'A';
    if(c >= 'a' && c <= 'z') return c - 'a' + 26;
    if(c >= '0' && c <= '9') return c - '0' + 52;
    if(c == '+') return 62;
    if(c == '/') return 63;
    if(c == '=') return -2;
    return -1;
}

int base64_decode(const char *in, char *out, size_t out_max)
{
    if(!in || !out || out_max == 0) return -1;
    size_t i=0, j=0;
    int val[4];
    int v_cnt=0;
    memset(out,0,out_max);
    while(in[i] != '\0')
    {
        char c = in[i++];
        if(c == ' ' || c == '\t' || c == '\r' || c == '\n') continue;
        int v = b64_char_val(c);
        if(v == -1) return -1;
        val[v_cnt++] = v;
        if(v_cnt ==4)
        {
            unsigned int bin = ((unsigned int)(val[0] & 0x3f) << 18)
                             | ((unsigned int)(val[1] & 0x3f) << 12)
                             | ((unsigned int)(val[2] & 0x3f) << 6)
                             |  (unsigned int)(val[3] & 0x3f);
            int out_bytes = 3;
            if (val[2] == -2) out_bytes = 1;
            else if (val[3] == -2) out_bytes = 2;
            for (int t = 0; t < out_bytes; t++) {
                if (j < out_max - 1) out[j++] = (char)((bin >> (16 - 8 * t)) & 0xff);
            }
            v_cnt=0;
        }
    }
    return 0;
}

int parse_basic_auth(HttpRequest *req, char *auth_user, char *auth_pwd)
{
    if (!req || !auth_user || !auth_pwd) return -1;
    memset(auth_user,0,32);
    memset(auth_pwd,0,32);
    const char *hdr = http_get_header(req, "Authorization");
    if(!hdr) return -1;
    if(strncasecmp(hdr, "Basic ", 6) != 0) return -1;
    const char *b64_str = hdr + 6;
    char decode_buf[128] = {0};
    if(base64_decode(b64_str, decode_buf, sizeof(decode_buf)) !=0)
        return -1;
    char *colon = strchr(decode_buf, ':');
    if(!colon) return -1;
    size_t ulen = (size_t)(colon - decode_buf);
    if(ulen >=32) ulen=31;
    memcpy(auth_user, decode_buf, ulen);
    auth_user[ulen] = '\0';
    {
        size_t plen = strlen(colon + 1);
        if (plen > 31) plen = 31;
        memcpy(auth_pwd, colon + 1, plen);
        auth_pwd[plen] = '\0';
    }
    return 0;
}

/**
 * @brief 安全字符串拷贝，自动补零截断
 */
static void str_safe_cpy(char *dst, const char *src, size_t max)
{
    if (!dst || !src || max == 0)
        return;
    size_t n = strlen(src);
    if (n > max - 1) n = max - 1;
    memcpy(dst, src, n);
    dst[n] = '\0';
}

/**
 * @brief 校验字符串是否为合法非负十进制数字
 */
static int str_is_valid_uint(const char *val, int *out_num)
{
    if (!val || !out_num || *val == '\0')
        return 0;
    char *endptr = NULL;
    long num = strtol(val, &endptr, 10);
    if (endptr == val || *endptr != '\0' || num < 0 || num > INT_MAX)
        return 0;
    *out_num = (int)num;
    return 1;
}

/**
 * @brief 根据key获取header value，不区分大小写
 */
const char* http_get_header(HttpRequest *req, const char *key)
{
    if (!req || !key)
        return NULL;
    for (int i = 0; i < req->header_cnt; i++)
    {
        if (strcasecmp(req->headers[i].key, key) == 0)
        {
            return req->headers[i].value;
        }
    }
    return NULL;
}

/* 大小写不敏感的子串查找：避免依赖 GNU 的 strcasestr */
static int ci_contains(const char *hay, const char *needle)
{
    if (!hay || !needle || *needle == '\0') return 0;
    size_t n = strlen(needle);
    for (const char *p = hay; *p; p++)
        if (strncasecmp(p, needle, n) == 0) return 1;
    return 0;
}

int http_path_decode(const char *src, char *dst, size_t dst_max)
{
    if (!src || !dst || dst_max < 2) return -1;
    size_t j = 0;
    for (size_t i = 0; src[i] != '\0'; )
    {
        unsigned char ch;
        if (src[i] == '%')
        {
            if (src[i+1] == '\0' || src[i+2] == '\0') return -1;
            int h1 = hex2c(src[i+1]);
            int h2 = hex2c(src[i+2]);
            if (h1 < 0 || h2 < 0) return -1;
            ch = (unsigned char)((h1 << 4) | h2);
            if (ch == 0) return -1;
            i += 3;
        }
        else
        {
            ch = (unsigned char)src[i];
            i++;
        }
        if (ch < 0x20 || ch == 0x7f) return -1;   /* 控制字符直接拒绝 */
        if (j >= dst_max - 1) return -1;
        dst[j++] = (char)ch;
    }
    dst[j] = '\0';
    return 0;
}

/**
 * @brief 增量解析一个 HTTP 请求（可处理半包与粘包）
 * @param buf      收到的字节流（可包含多个请求）
 * @param buf_len  字节流长度
 * @param req      输出：解析结果
 * @param consumed 输出：本次请求占用的字节数（剩余留给下一次解析）
 * @return HTTP_PARSE_OK / HTTP_PARSE_BAD / HTTP_PARSE_INCOMPLETE /
 *         HTTP_PARSE_UNSUPPORTED / HTTP_PARSE_TOO_LARGE / HTTP_PARSE_URI_LONG
 */
int http_parse(const char *buf, int buf_len, HttpRequest *req, int *consumed)
{
    if (!req) return HTTP_PARSE_BAD;
    memset(req, 0, sizeof(HttpRequest));
    req->content_length = -1;
    if (consumed) *consumed = 0;
    if (!buf) return HTTP_PARSE_BAD;
    if (buf_len <= 0) return HTTP_PARSE_INCOMPLETE;

    /* ===================== 1. 请求行 ===================== */
    int nl = -1;
    for (int i = 0; i < buf_len; i++)
    {
        if (buf[i] == '\n') { nl = i; break; }
    }
    if (nl < 0) return HTTP_PARSE_INCOMPLETE;

    int llen = nl;
    if (llen > 0 && buf[llen - 1] == '\r') llen--;
    if (llen <= 0) return HTTP_PARSE_BAD;

    char line[512];
    if (llen >= (int)sizeof(line)) return HTTP_PARSE_URI_LONG;
    memcpy(line, buf, (size_t)llen);
    line[llen] = '\0';

    char method[HTTP_METHOD_BUF], uri_raw[512], ver[HTTP_VER_BUF];
    if (sscanf(line, "%31s %511s %15s", method, uri_raw, ver) != 3)
        return HTTP_PARSE_BAD;

    /* 方法白名单 */
    static const char *valid_methods[] = {"GET", "POST", "PUT", "DELETE", "HEAD", "OPTIONS"};
    int method_valid = 0;
    for (size_t i = 0; i < sizeof(valid_methods)/sizeof(valid_methods[0]); i++)
    {
        if (strcmp(method, valid_methods[i]) == 0) { method_valid = 1; break; }
    }
    if (!method_valid) return HTTP_PARSE_BAD;

    /* 版本校验：只接受 HTTP/1.0 与 HTTP/1.1，默认持久连接按版本给出 */
    int http11 = 0;
    if (strcmp(ver, "HTTP/1.1") == 0) http11 = 1;
    else if (strcmp(ver, "HTTP/1.0") != 0) return HTTP_PARSE_BAD;

    if (strlen(uri_raw) >= HTTP_URI_BUF) return HTTP_PARSE_URI_LONG;
    for (const char *c = uri_raw; *c; c++)
    {
        if ((unsigned char)*c < 0x20 || (unsigned char)*c == 0x7f) return HTTP_PARSE_BAD;
    }

    str_safe_cpy(req->method, method, HTTP_METHOD_BUF);
    str_safe_cpy(req->uri, uri_raw, HTTP_URI_BUF);
    str_safe_cpy(req->version, ver, HTTP_VER_BUF);

    /* 剥离 query string：路由与静态文件只看 path，日志仍用原始 uri */
    {
        const char *q = strchr(uri_raw, '?');
        if (q)
        {
            size_t plen = (size_t)(q - uri_raw);
            if (plen >= HTTP_URI_BUF) plen = HTTP_URI_BUF - 1;
            memcpy(req->path, uri_raw, plen);
            req->path[plen] = '\0';
        }
        else
        {
            str_safe_cpy(req->path, uri_raw, HTTP_URI_BUF);
        }
    }

    req->keep_alive = http11 ? 1 : 0;

    /* ===================== 2. 请求头 ===================== */
    int pos = nl + 1;
    while (1)
    {
        if (pos >= buf_len) return HTTP_PARSE_INCOMPLETE;
        int hnl = -1;
        for (int i = pos; i < buf_len; i++)
        {
            if (buf[i] == '\n') { hnl = i; break; }
        }
        if (hnl < 0) return HTTP_PARSE_INCOMPLETE;

        int hlen = hnl - pos;
        if (hlen > 0 && buf[pos + hlen - 1] == '\r') hlen--;
        if (hlen == 0) { pos = hnl + 1; break; }   /* 空行 => 头部结束 */

        if (req->header_cnt >= MAX_HDR_COUNT) return HTTP_PARSE_BAD;

        char hline[512];
        if (hlen >= (int)sizeof(hline)) return HTTP_PARSE_BAD;
        memcpy(hline, buf + pos, (size_t)hlen);
        hline[hlen] = '\0';

        char *colon = strchr(hline, ':');
        if (!colon) { pos = hnl + 1; continue; }   /* 无冒号的非法头行跳过 */

        *colon = '\0';
        char *k = hline;
        char *v = colon + 1;
        while (*k == ' ' || *k == '\t') k++;
        char *kt = k + strlen(k);
        while (kt > k && (kt[-1] == ' ' || kt[-1] == '\t')) *--kt = '\0';
        while (*v == ' ' || *v == '\t') v++;
        char *vt = v + strlen(v);
        while (vt > v && (vt[-1] == ' ' || vt[-1] == '\t')) *--vt = '\0';
        if (*k == '\0') { pos = hnl + 1; continue; }

        str_safe_cpy(req->headers[req->header_cnt].key, k, HDR_KEY_BUF);
        str_safe_cpy(req->headers[req->header_cnt].value, v, HDR_VAL_BUF);

        /* 不支持的传输编码直接拒绝，避免把它当普通 body 解析 */
        if (strcasecmp(k, "Transfer-Encoding") == 0 && strcasecmp(v, "identity") != 0)
            return HTTP_PARSE_UNSUPPORTED;

        if (strcasecmp(k, "Connection") == 0)
        {
            if (ci_contains(v, "close")) req->keep_alive = 0;
            else if (ci_contains(v, "keep-alive")) req->keep_alive = 1;
        }

        if (strcasecmp(k, "Content-Length") == 0)
        {
            int cl = -1;
            if (!str_is_valid_uint(v, &cl)) return HTTP_PARSE_BAD;
            if (req->has_content_length && cl != req->content_length)
                return HTTP_PARSE_BAD;   /* 重复且不一致的 CL 视为走私攻击 */
            req->content_length = cl;
            req->has_content_length = 1;
        }

        req->header_cnt++;
        pos = hnl + 1;
    }

    /* ===================== 3. 请求体（按 Content-Length 收满） ===================== */
    if (req->has_content_length)
    {
        if (req->content_length > HTTP_BODY_BUF - 1) return HTTP_PARSE_TOO_LARGE;
        if (buf_len - pos < req->content_length) return HTTP_PARSE_INCOMPLETE;
        memcpy(req->body, buf + pos, (size_t)req->content_length);
        req->body[req->content_length] = '\0';
        req->body_len = req->content_length;
        pos += req->content_length;
    }
    else
    {
        req->body_len = 0;
        req->body[0] = '\0';
    }

    if (consumed) *consumed = pos;
    return HTTP_PARSE_OK;
}
