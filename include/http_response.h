#ifndef HTTP_RESPONSE_H
#define HTTP_RESPONSE_H
#define RESP_BUF 4096

typedef enum http_status_code {
    HTTP_OK = 200,
    HTTP_BAD_REQUEST = 400,
    HTTP_UNAUTHORIZED = 401,
    HTTP_FORBIDDEN = 403,
    HTTP_NOT_FOUND = 404,
    HTTP_METHOD_NOT_ALLOWED = 405,
    HTTP_PAYLOAD_TOO_LARGE = 413,
    HTTP_URI_TOO_LONG = 414,
    HTTP_UNSUPPORTED_MEDIA = 415,
    HTTP_SERVER_ERR = 500,
    HTTP_SERVICE_UNAVAILABLE = 503
} http_status_code_t;

/* 响应包：
 *  - 普通响应：resp_buf 内含"头 + 体内联"，buf_len 为总长度；
 *  - 静态文件：resp_buf 只含头部，buf_len 为头部长度；文件由 file_fd 承载，
 *    file_len 为文件大小，网络层用 sendfile 边读边发，发送完负责 close(file_fd)。 */
typedef struct {
    int http_status;
    char resp_buf[RESP_BUF];
    int buf_len;
    int keep_alive;
    int file_fd;   /* -1 表示无文件体 */
    long file_len; /* 文件体总字节数 */
} HttpResponsePackage;

/* 统一响应入口：allow_methods仅405使用，其余传NULL */
int http_make_response(http_status_code_t code, const char *uri, int keep_alive, const char *allow_methods, HttpResponsePackage *pkg);
/* 带内容类型与内联体的响应（200 文本等） */
int http_make_body(HttpResponsePackage *pkg, http_status_code_t code, const char *content_type,
                   const char *body, int body_len, int keep_alive);
int http_make_plain_200(HttpResponsePackage *pkg, const char *body, int body_len, int keep_alive);
/* OPTIONS 应答：Allow + 空体 */
int http_make_options(HttpResponsePackage *pkg, const char *allow, int keep_alive);
/* 静态文件：只构造头部，文件 fd 交给网络层；返回 0/-1(500)/-2(403)/-3(404) */
int http_make_static_file_resp(HttpResponsePackage *pkg, const char *file_path, int keep_alive);
/* 初始化响应包（file_fd=-1），所有分支都应先调用它 */
void http_pkg_reset(HttpResponsePackage *pkg);
#endif
