#define _GNU_SOURCE
#include "bochix_net.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netdb.h>
#include <openssl/ssl.h>
#include <openssl/err.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

static bool parse_url(const char *url, bool *https_out, char *host_out, size_t host_sz,
                      int *port_out, char *path_out, size_t path_sz)
{
    const char *p = url;
    if (strncmp(p, "https://", 8) == 0) {
        *https_out = true;
        *port_out = 443;
        p += 8;
    } else if (strncmp(p, "http://", 7) == 0) {
        *https_out = false;
        *port_out = 80;
        p += 7;
    } else {
        return false;
    }

    const char *slash = strchr(p, '/');
    const char *host_end = slash ? slash : (p + strlen(p));
    const char *colon = memchr(p, ':', (size_t)(host_end - p));

    if (colon) {
        size_t hlen = (size_t)(colon - p);
        if (hlen == 0 || hlen >= host_sz) return false;
        memcpy(host_out, p, hlen);
        host_out[hlen] = '\0';
        *port_out = atoi(colon + 1);
    } else {
        size_t hlen = (size_t)(host_end - p);
        if (hlen == 0 || hlen >= host_sz) return false;
        memcpy(host_out, p, hlen);
        host_out[hlen] = '\0';
    }

    if (slash) snprintf(path_out, path_sz, "%s", slash);
    else snprintf(path_out, path_sz, "/");
    return (*port_out > 0 && *port_out <= 65535);
}

static char *decode_chunked(const char *src, size_t src_len, size_t *out_len)
{
    char *dst = malloc(src_len + 1);
    if (!dst) return NULL;
    size_t pos = 0, out = 0;
    while (pos < src_len) {
        const char *crlf = memmem(src + pos, src_len - pos, "\r\n", 2);
        if (!crlf) break;
        char hex[20];
        size_t hlen = (size_t)(crlf - (src + pos));
        if (hlen >= sizeof(hex)) hlen = sizeof(hex) - 1;
        memcpy(hex, src + pos, hlen);
        hex[hlen] = '\0';
        unsigned long chunk_sz = strtoul(hex, NULL, 16);
        pos = (size_t)(crlf - src) + 2;
        if (chunk_sz == 0) break;
        if (pos + chunk_sz > src_len) chunk_sz = src_len - pos;
        memcpy(dst + out, src + pos, chunk_sz);
        out += chunk_sz;
        pos += chunk_sz;
        if (pos + 2 <= src_len && src[pos] == '\r' && src[pos + 1] == '\n') pos += 2;
    }
    dst[out] = '\0';
    if (out_len) *out_len = out;
    return dst;
}

int bochix_http_req(const char *method, const char *url,
                    const char *bearer_token, const char *json_body,
                    char **resp_body_out, size_t *resp_len_out,
                    int timeout_sec)
{
    if (resp_body_out) *resp_body_out = NULL;
    if (resp_len_out) *resp_len_out = 0;
    if (!method || !url || !*url) return -1;

    bool use_tls = false;
    char host[128], path[512];
    int port = 80;
    if (!parse_url(url, &use_tls, host, sizeof(host), &port, path, sizeof(path))) {
        return -2;
    }

    char port_s[12];
    snprintf(port_s, sizeof(port_s), "%d", port);

    struct addrinfo hints;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    struct addrinfo *res = NULL;
    if (getaddrinfo(host, port_s, &hints, &res) != 0 || !res) {
        return -3;
    }

    int fd = -1;
    for (struct addrinfo *ai = res; ai; ai = ai->ai_next) {
        fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0) continue;
        struct timeval tv = { .tv_sec = timeout_sec > 0 ? timeout_sec : 4, .tv_usec = 0 };
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
        if (connect(fd, ai->ai_addr, ai->ai_addrlen) == 0) break;
        close(fd);
        fd = -1;
    }
    freeaddrinfo(res);
    if (fd < 0) return -4;

    SSL_CTX *ctx = NULL;
    SSL *ssl = NULL;
    if (use_tls) {
        ctx = SSL_CTX_new(TLS_client_method());
        if (!ctx) { close(fd); return -5; }
        ssl = SSL_new(ctx);
        if (!ssl) { SSL_CTX_free(ctx); close(fd); return -5; }
        SSL_set_tlsext_host_name(ssl, host);
        SSL_set_fd(ssl, fd);
        if (SSL_connect(ssl) != 1) {
            SSL_free(ssl);
            SSL_CTX_free(ctx);
            close(fd);
            return -6;
        }
    }

    size_t body_len = json_body ? strlen(json_body) : 0;
    size_t req_cap = body_len + 1024;
    char *req = malloc(req_cap);
    if (!req) {
        if (ssl) SSL_free(ssl);
        if (ctx) SSL_CTX_free(ctx);
        close(fd);
        return -7;
    }

    int rlen = snprintf(req, req_cap,
        "%s %s HTTP/1.1\r\n"
        "Host: %s:%d\r\n"
        "User-Agent: BochiX/1.0\r\n"
        "Accept: application/json\r\n"
        "Connection: close\r\n"
        "%s%s%s"
        "%s%zu\r\n"
        "\r\n%s",
        method, path, host, port,
        (bearer_token && *bearer_token) ? "Authorization: Bearer " : "",
        (bearer_token && *bearer_token) ? bearer_token : "",
        (bearer_token && *bearer_token) ? "\r\n" : "",
        body_len > 0 ? "Content-Type: application/json\r\nContent-Length: " : "Content-Length: ",
        body_len,
        body_len > 0 ? json_body : "");

    size_t sent = 0;
    while (sent < (size_t)rlen) {
        ssize_t n = use_tls ? SSL_write(ssl, req + sent, (int)((size_t)rlen - sent))
                            : send(fd, req + sent, (size_t)rlen - sent, MSG_NOSIGNAL);
        if (n <= 0) {
            free(req);
            if (ssl) SSL_free(ssl);
            if (ctx) SSL_CTX_free(ctx);
            close(fd);
            return -8;
        }
        sent += (size_t)n;
    }
    free(req);

    /* Cap response at 512 KB (plenty for Home Assistant /api/states) */
    size_t cap = 16384, len = 0;
    const size_t max_cap = 512 * 1024;
    char *raw = malloc(cap);
    if (!raw) {
        if (ssl) SSL_free(ssl);
        if (ctx) SSL_CTX_free(ctx);
        close(fd);
        return -7;
    }

    for (;;) {
        if (len + 4096 >= cap) {
            if (cap >= max_cap) break;
            size_t ncap = cap * 2;
            if (ncap > max_cap) ncap = max_cap;
            char *nb = realloc(raw, ncap);
            if (!nb) break;
            raw = nb;
            cap = ncap;
        }
        ssize_t n = use_tls ? SSL_read(ssl, raw + len, (int)(cap - len - 1))
                            : recv(fd, raw + len, cap - len - 1, 0);
        if (n <= 0) break;
        len += (size_t)n;
    }
    raw[len] = '\0';

    if (ssl) { SSL_shutdown(ssl); SSL_free(ssl); }
    if (ctx) SSL_CTX_free(ctx);
    close(fd);

    char *hdr_end = strstr(raw, "\r\n\r\n");
    if (!hdr_end) {
        free(raw);
        return -9;
    }
    *hdr_end = '\0';
    int status = 0;
    sscanf(raw, "HTTP/%*d.%*d %d", &status);
    bool is_chunked = (strcasestr(raw, "Transfer-Encoding: chunked") != NULL);

    const char *body_start = hdr_end + 4;
    size_t body_sz = len - (size_t)(body_start - raw);

    if (resp_body_out) {
        if (is_chunked) {
            *resp_body_out = decode_chunked(body_start, body_sz, resp_len_out);
        } else {
            char *out = malloc(body_sz + 1);
            if (out) {
                memcpy(out, body_start, body_sz);
                out[body_sz] = '\0';
                *resp_body_out = out;
                if (resp_len_out) *resp_len_out = body_sz;
            }
        }
    }
    free(raw);
    return status;
}
