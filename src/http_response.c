#include "http_response.h"
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/types.h>

static const char* get_mime_type(const char *path)
{
    typedef struct {const char *suffix; const char *mime;} mime_map_t;
    static const mime_map_t table[] = {
        {".html","text/html; charset=utf-8"},
        {".css","text/css; charset=utf-8"},
        {".js","application/javascript; charset=utf-8"},
        {".png","image/png"},
        {".jpg","image/jpeg"},
        {".jpeg","image/jpeg"},
        {".gif","image/gif"},
        {".ico","image/x-icon"},
        {NULL,"application/octet-stream"}
    };
    const char *dot = strrchr(path, '.');
    if (!dot) return table[sizeof(table)/sizeof(mime_map_t)-1].mime;
    for(int i=0;table[i].suffix;i++)
        if(strcmp(dot,table[i].suffix)==0) return table[i].mime;
    return table[sizeof(table)/sizeof(mime_map_t)-1].mime;
}

static const char* reason_phrase(int code)
{
    switch (code) {
        case 200: return "OK";
        case 400: return "Bad Request";
        case 401: return "Unauthorized";
        case 403: return "Forbidden";
        case 404: return "Not Found";
        case 405: return "Method Not Allowed";
        case 413: return "Payload Too Large";
        case 414: return "URI Too Long";
        case 415: return "Unsupported Media Type";
        case 500: return "Internal Server Error";
        case 503: return "Service Unavailable";
        default:  return "OK";
    }
}

/* 只有这些状态码允许沿用连接：请求本身没被破坏，客户端可继续复用 */
static int code_keeps_alive(int code)
{
    return code == 200 || code == 401 || code == 405;
}

/* 错误页里会回显 URI，必须转义，避免反射型 XSS */
static void html_escape(const char *src, char *dst, size_t max)
{
    size_t j = 0;
    if (!dst || max == 0) return;
    for (const char *p = src; p && *p; p++)
    {
        const char *rep = NULL;
        switch (*p) {
            case '<':  rep = "&lt;";   break;
            case '>':  rep = "&gt;";   break;
            case '&':  rep = "&amp;";  break;
            case '"':  rep = "&quot;"; break;
            case '\'': rep = "&#39;";  break;
            default: break;
        }
        if (rep) {
            size_t rl = strlen(rep);
            if (j + rl >= max) break;
            memcpy(dst + j, rep, rl);
            j += rl;
        } else {
            if (j + 1 >= max) break;
            dst[j++] = *p;
        }
    }
    dst[j] = '\0';
}

void http_pkg_reset(HttpResponsePackage *pkg)
{
    if (!pkg) return;
    memset(pkg, 0, sizeof(HttpResponsePackage));
    pkg->file_fd = -1;
}

static int build_error(char *buf, int max, int code, const char *detail, int keep_alive, const char *allow)
{
    char esc[512];
    char html[700];
    html_escape(detail ? detail : "", esc, sizeof(esc));
    int bl = snprintf(html, sizeof(html), "<h1>%d %s</h1><p>%s</p>", code, reason_phrase(code), esc);
    if (bl < 0 || bl >= (int)sizeof(html)) return -1;

    const char *conn = keep_alive ? "keep-alive" : "close";
    int ret;
    if (code == 401)
    {
        ret = snprintf(buf, max,
            "HTTP/1.1 401 Unauthorized\r\n"
            "WWW-Authenticate: Basic realm=\"User Area\"\r\n"
            "Content-Type: text/html; charset=utf-8\r\n"
            "Content-Length: %d\r\n"
            "Connection: %s\r\n\r\n%s", bl, conn, html);
    }
    else if (code == 405)
    {
        ret = snprintf(buf, max,
            "HTTP/1.1 405 Method Not Allowed\r\n"
            "Allow: %s\r\n"
            "Content-Type: text/html; charset=utf-8\r\n"
            "Content-Length: %d\r\n"
            "Connection: %s\r\n\r\n%s",
            (allow && *allow) ? allow : "GET", bl, conn, html);
    }
    else
    {
        ret = snprintf(buf, max,
            "HTTP/1.1 %d %s\r\n"
            "Content-Type: text/html; charset=utf-8\r\n"
            "Content-Length: %d\r\n"
            "Connection: %s\r\n\r\n%s",
            code, reason_phrase(code), bl, conn, html);
    }
    return (ret < 0 || ret >= max) ? -1 : 0;
}

int http_make_response(http_status_code_t code, const char *uri, int keep_alive, const char *allow_methods, HttpResponsePackage *pkg)
{
    if (!pkg) return -1;
    http_pkg_reset(pkg);
    int ka = keep_alive && code_keeps_alive((int)code);
    pkg->http_status = (int)code;
    pkg->keep_alive = ka;
    int ret = build_error(pkg->resp_buf, RESP_BUF, (int)code, uri, ka, allow_methods);
    pkg->buf_len = (ret == 0) ? (int)strlen(pkg->resp_buf) : 0;
    return ret;
}

int http_make_body(HttpResponsePackage *pkg, http_status_code_t code, const char *content_type,
                   const char *body, int body_len, int keep_alive)
{
    if (!pkg || !content_type) return -1;
    http_pkg_reset(pkg);
    if (!body) body_len = 0;
    int ka = keep_alive && code_keeps_alive((int)code);

    char hdr[160];
    int max_body = RESP_BUF - (int)sizeof(hdr) - 2;
    if (body_len > max_body) body_len = max_body;   /* 截断时同步修改 CL，保持一致 */
    int hl = snprintf(hdr, sizeof(hdr),
        "HTTP/1.1 %d %s\r\n"
        "Content-Type: %s\r\n"
        "Content-Length: %d\r\n"
        "Connection: %s\r\n\r\n",
        (int)code, reason_phrase((int)code), content_type, body_len,
        ka ? "keep-alive" : "close");
    if (hl < 0 || hl >= (int)sizeof(hdr)) return -1;

    memcpy(pkg->resp_buf, hdr, (size_t)hl);
    if (body_len > 0) memcpy(pkg->resp_buf + hl, body, (size_t)body_len);
    pkg->buf_len = hl + body_len;
    pkg->http_status = (int)code;
    pkg->keep_alive = ka;
    return 0;
}

int http_make_plain_200(HttpResponsePackage *pkg, const char *body, int body_len, int keep_alive)
{
    return http_make_body(pkg, HTTP_OK, "text/plain; charset=utf-8", body, body_len, keep_alive);
}

int http_make_options(HttpResponsePackage *pkg, const char *allow, int keep_alive)
{
    if (!pkg) return -1;
    http_pkg_reset(pkg);
    int hl = snprintf(pkg->resp_buf, RESP_BUF,
        "HTTP/1.1 200 OK\r\n"
        "Allow: %s\r\n"
        "Content-Length: 0\r\n"
        "Connection: %s\r\n\r\n",
        (allow && *allow) ? allow : "GET", keep_alive ? "keep-alive" : "close");
    if (hl < 0 || hl >= RESP_BUF) return -1;
    pkg->buf_len = hl;
    pkg->http_status = HTTP_OK;
    pkg->keep_alive = keep_alive ? 1 : 0;
    return 0;
}

/* 静态文件：头部写进 resp_buf，文件本身交给网络层 sendfile，
 * 彻底避免旧实现"4KB 缓冲区 + 100KB 文件"的越界读。 */
int http_make_static_file_resp(HttpResponsePackage *pkg, const char *file_path, int keep_alive)
{
    if (!pkg || !file_path) return -1;
    http_pkg_reset(pkg);

    struct stat st;
    if (stat(file_path, &st) != 0) return -3;
    if (!S_ISREG(st.st_mode)) return -2;          /* 目录/设备文件一律拒绝 */
    if (access(file_path, R_OK) != 0) return -2;

    int fd = open(file_path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -1;

    const char *mime = get_mime_type(file_path);
    const char *conn = keep_alive ? "keep-alive" : "close";
    int hdr = snprintf(pkg->resp_buf, RESP_BUF,
        "HTTP/1.1 200 OK\r\n"
        "Content-Type: %s\r\n"
        "Content-Length: %lld\r\n"
        "Connection: %s\r\n\r\n",
        mime, (long long)st.st_size, conn);
    if (hdr < 0 || hdr >= RESP_BUF) { close(fd); return -1; }

    pkg->buf_len = hdr;
    pkg->http_status = HTTP_OK;
    pkg->keep_alive = keep_alive ? 1 : 0;
    pkg->file_fd = fd;
    pkg->file_len = (long)st.st_size;
    return 0;
}
