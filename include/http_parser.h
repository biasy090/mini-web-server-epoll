#ifndef HTTP_PARSER_H
#define HTTP_PARSER_H
#include <stddef.h>

#define HTTP_METHOD_BUF 32
#define HTTP_URI_BUF    256
#define HTTP_VER_BUF    16
#define HDR_KEY_BUF     64
#define HDR_VAL_BUF     256
#define MAX_HDR_COUNT   64
#define HTTP_BODY_BUF   4096

/* http_parse 返回值 */
#define HTTP_PARSE_OK           0   /* 解析出一个完整请求 */
#define HTTP_PARSE_BAD         -1   /* 报文非法 -> 400 */
#define HTTP_PARSE_INCOMPLETE  -2   /* 数据尚未收全 -> 继续读 */
#define HTTP_PARSE_UNSUPPORTED -3   /* chunked 等不支持 -> 400 */
#define HTTP_PARSE_TOO_LARGE   -4   /* 请求体超出缓冲 -> 413 */
#define HTTP_PARSE_URI_LONG    -5   /* URI 超长 -> 414 */

struct Header {
    char key[HDR_KEY_BUF];
    char value[HDR_VAL_BUF];
};

typedef struct HttpRequest {
    char method[HTTP_METHOD_BUF];
    char uri[HTTP_URI_BUF];   /* 原始 URI，含 query，仅用于日志 */
    char path[HTTP_URI_BUF];  /* 剥离 query string 后的路径，用于路由/静态文件 */
    char version[HTTP_VER_BUF];
    struct Header headers[MAX_HDR_COUNT];
    int header_cnt;
    char body[HTTP_BODY_BUF];
    int body_len;
    int keep_alive;
    /* Day13 新增 -1=无/非法数字，>=0合法长度 */
    int content_length;
    int has_content_length;
} HttpRequest;

/* 增量解析：buf 可包含一个以上请求（pipeline）。
 * consumed 输出本次请求实际占用的字节数，剩余字节由调用方保留给下一个请求。
 * 返回 HTTP_PARSE_* 之一。 */
int http_parse(const char *buf, int buf_len, HttpRequest *req, int *consumed);

static inline int hex2c(char ch)
{
    if(ch >= '0' && ch <= '9') return ch - '0';
    if(ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
    if(ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    return -1;
}

/* 表单/查询串解码：'+' 视为空格，非法 %xx 直接返回 -1（不再静默放过） */
static inline int url_decode_strict(const char *src, char *dst, size_t dst_max, int plus_as_space)
{
    size_t i = 0, j = 0;
    if (!src || !dst || dst_max == 0) return -1;
    while(src[i] != '\0')
    {
        if(j >= dst_max - 1) { dst[j] = '\0'; return -1; }  /* 超长视为非法，避免截断歧义 */
        if(src[i] == '%')
        {
            if(src[i+1] == '\0' || src[i+2] == '\0') return -1;
            int h1 = hex2c(src[i+1]);
            int h2 = hex2c(src[i+2]);
            if(h1 == -1 || h2 == -1) return -1;
            unsigned char ch = (unsigned char)((h1 << 4) | h2);
            if(ch == 0) return -1;                 /* %00 直接拒绝 */
            dst[j++] = (char)ch;
            i += 3;
            continue;
        }
        if(src[i] == '+' && plus_as_space)
            dst[j++] = ' ';
        else
            dst[j++] = src[i];
        i++;
    }
    dst[j] = '\0';
    return 0;
}

static inline void url_decode(const char *src, char *dst, size_t dst_max)
{
    size_t i = 0, j = 0;
    while(src[i] != '\0' && j < dst_max - 1)
    {
        if(src[i] == '%' && src[i+1] != '\0' && src[i+2] != '\0')
        {
            int h1 = hex2c(src[i+1]);
            int h2 = hex2c(src[i+2]);
            if(h1 != -1 && h2 != -1)
            {
                dst[j++] = (char)(h1 << 4 | h2);
                i += 3;
                continue;
            }
        }
        if(src[i] == '+')
            dst[j++] = ' ';
        else
            dst[j++] = src[i];
        i++;
    }
    dst[j] = '\0';
}

/* 路径解码：仅解 %xx，'+' 原样保留；用于路由匹配与静态文件定位 */
int http_path_decode(const char *src, char *dst, size_t dst_max);

// Day13 新增工具函数：根据key获取header value，返回NULL不存在
const char* http_get_header(HttpRequest *req, const char *key);
// 移除 static！
int base64_decode(const char *in, char *out, size_t out_max);
int parse_basic_auth(HttpRequest *req, char *auth_user, char *auth_pwd);
#endif
