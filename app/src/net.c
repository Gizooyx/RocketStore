/* RocketStore for PS4 - HTTP via libSceHttp. GPL-3.0-or-later. */
#include "common.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <orbis/Http.h>
#include <orbis/Net.h>
#include <orbis/Ssl.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

static int http_ctx = -1;
static const char* UA = "RocketStore/" OS_VERSION " (PS4)";

bool net_init(void) {
    sceNetInit();
    int pool = sceNetPoolCreate("rocketstore", 128 * 1024, 0);
    if (pool < 0) { plat_log("sceNetPoolCreate 0x%08X", (unsigned)pool); return false; }
    int ssl = sceSslInit(1024 * 1024);
    if (ssl < 0) { plat_log("sceSslInit 0x%08X", (unsigned)ssl); return false; }
    http_ctx = sceHttpInit(pool, ssl, 1024 * 1024);
    if (http_ctx < 0) { plat_log("sceHttpInit 0x%08X", (unsigned)http_ctx); return false; }
    return true;
}

typedef struct { int tpl, conn, req; } Http;

static void http_close(Http* h) {
    if (h->req > 0) sceHttpDeleteRequest(h->req);
    if (h->conn > 0) sceHttpDeleteConnection(h->conn);
    if (h->tpl > 0) sceHttpDeleteTemplate(h->tpl);
}

/* Opens a request and sends it; returns the HTTP status, or <0 */
static int http_open(Http* h, const char* url, int method, const void* body, size_t body_len, uint64_t* length) {
    memset(h, 0, sizeof *h);
    *length = 0;
    if (http_ctx < 0) return -1;
    if ((h->tpl = sceHttpCreateTemplate(http_ctx, UA, ORBIS_HTTP_VERSION_1_1, 1)) < 0) return h->tpl;
    sceHttpSetConnectTimeOut(h->tpl, 10 * 1000 * 1000);
    sceHttpSetAutoRedirect(h->tpl, 1); /* GitHub release links redirect to their download server */
    /* The PS4's certificate store (FW 11.52) does not know the CA of GitHub's download server (error 0x8095F00C).
     * Server verification is off; every package is checked afterwards (PKG header, title ID, exact size). */
    sceHttpsDisableOption(h->tpl, 0x01);
    if ((h->conn = sceHttpCreateConnectionWithURL(h->tpl, url, true)) < 0) return h->conn;
    if ((h->req = sceHttpCreateRequestWithURL(h->conn, method, url, body_len)) < 0) return h->req;
    int ret = sceHttpSendRequest(h->req, body, body_len);
    if (ret < 0) return ret;
    int32_t status = 0;
    if ((ret = sceHttpGetStatusCode(h->req, &status)) < 0) return ret;
    int32_t type = 0;
    size_t len = 0;
    if (sceHttpGetResponseContentLength(h->req, &type, &len) == 0 && type == ORBIS_HTTP_CONTENTLEN_EXIST) *length = len;
    return status;
}

/* libSceHttp fails on GitHub's certificates (0x8095F00C), so https:// goes over the app's own TLS,
 * into a temporary file that is read back into memory. */
static int https_get(const char* url, uint8_t** out, size_t* out_len) {
    static int seq;
    char path[96];
    snprintf(path, sizeof path, OS_TMP_DIR "/get%d.part", __sync_fetch_and_add(&seq, 1));
    int status = https_download(url, path, NULL, NULL);
    if (status == 200) {
        uint8_t* b = NULL;
        size_t n = plat_read_file(path, &b);
        if (!b) b = calloc(1, 1); /* an empty answer is still an answer */
        if (b) { *out = b; *out_len = n; } else status = -3;
    }
    remove(path);
    return status;
}

int net_get(const char* url, uint8_t** out, size_t* out_len) {
    if (strncmp(url, "https://", 8) == 0) { *out = NULL; *out_len = 0; return https_get(url, out, out_len); }
    Http h;
    uint64_t length;
    *out = NULL;
    *out_len = 0;
    int status = http_open(&h, url, ORBIS_METHOD_GET, NULL, 0, &length);
    if (status != 200) { http_close(&h); return status; }
    size_t cap = length ? (size_t)length + 1 : 64 * 1024, n = 0;
    uint8_t* b = malloc(cap);
    for (;;) {
        if (!b) { status = -2; break; }
        if (n + 32 * 1024 + 1 > cap) { cap *= 2; uint8_t* nb = realloc(b, cap); if (!nb) { free(b); b = NULL; status = -2; break; } b = nb; }
        int r = sceHttpReadData(h.req, b + n, 32 * 1024);
        if (r < 0) { status = r; break; }
        if (r == 0) break;
        n += (size_t)r;
    }
    http_close(&h);
    if (status != 200) { free(b); return status; }
    b[n] = 0;
    *out = b;
    *out_len = n;
    return 200;
}

/* Plain http:// downloads in the local network go over a raw socket with big buffers:
 * libSceHttp reads in small blocks and was the bottleneck (about 0.3 MB/s). */
static int socket_download(const char* url, const char* path, progress_fn cb, void* user) {
    char host[64] = {0}, req[512];
    int port = 80;
    const char* p = url + 7;
    const char* slash = strchr(p, '/');
    const char* colon = strchr(p, ':');
    if (!slash) return -10;
    if (colon && colon < slash) { snprintf(host, sizeof host, "%.*s", (int)(colon - p), p); port = atoi(colon + 1); }
    else snprintf(host, sizeof host, "%.*s", (int)(slash - p), p);
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, host, &a.sin_addr) != 1) return -11;
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -12;
    int big = 4 * 1024 * 1024;
    setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &big, sizeof big);
    if (connect(fd, (struct sockaddr*)&a, sizeof a) != 0) { close(fd); return -13; }
    int n = snprintf(req, sizeof req, "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: %s\r\n\r\n", slash, host, UA);
    if (send(fd, req, n, 0) != n) { close(fd); return -14; }
    static uint8_t buf[2 * 1024 * 1024];
    size_t have = 0;
    char* body = NULL;
    while (have < 16384) {  /* read the response headers */
        ssize_t r = recv(fd, buf + have, 16384 - have, 0);
        if (r <= 0) { close(fd); return -15; }
        have += (size_t)r;
        buf[have] = 0;
        if ((body = strstr((char*)buf, "\r\n\r\n"))) break;
    }
    if (!body) { close(fd); return -16; }
    body += 4;
    int status = 0;
    sscanf((char*)buf, "HTTP/%*s %d", &status);
    uint64_t length = 0;
    char* cl = strstr((char*)buf, "\r\nContent-Length:");
    if (cl) length = strtoull(cl + 17, NULL, 10);
    if (status != 200) { close(fd); return status; }
    FILE* f = fopen(path, "wb");
    if (!f) { close(fd); return -3; }
    setvbuf(f, NULL, _IONBF, 0);
    size_t first = have - (size_t)((uint8_t*)body - buf);
    uint64_t done = 0;
    if (first) { if (fwrite(body, 1, first, f) != first) status = -4; done = first; }
    while (status == 200) {
        ssize_t r = recv(fd, buf, sizeof buf, MSG_WAITALL);
        if (r < 0) { status = -17; break; }
        if (r == 0) break;
        if (fwrite(buf, 1, (size_t)r, f) != (size_t)r) { status = -4; break; }
        done += (uint64_t)r;
        if (cb) cb(user, done, length);
        if (job_cancel) { status = OS_CANCELLED; break; }
        if (length && done >= length) break;
    }
    fclose(f);
    close(fd);
    if (status == 200 && length && done != length) status = -5;
    return status;
}

volatile int job_cancel;

int net_download(const char* url, const char* path, progress_fn cb, void* user) {
    if (strncmp(url, "https://", 8) == 0) return https_download(url, path, cb, user);
    if (strncmp(url, "http://", 7) == 0) {
        int st = socket_download(url, path, cb, user);
        if (st == 200 || st > 0) return st;
        plat_log("socket download failed (%d), falling back to libSceHttp", st);
    }
    Http h;
    uint64_t length;
    int status = http_open(&h, url, ORBIS_METHOD_GET, NULL, 0, &length);
    if (status != 200) { http_close(&h); return status; }
    FILE* f = fopen(path, "wb");
    if (!f) { http_close(&h); return -3; }
    static uint8_t buf[256 * 1024];
    uint64_t done = 0;
    for (;;) {
        int r = sceHttpReadData(h.req, buf, sizeof buf);
        if (r < 0) { status = r; break; }
        if (r == 0) break;
        if (fwrite(buf, 1, (size_t)r, f) != (size_t)r) { status = -4; break; }
        done += (uint64_t)r;
        if (cb) cb(user, done, length);
        if (job_cancel) { status = OS_CANCELLED; break; }
    }
    fclose(f);
    http_close(&h);
    if (status == 200 && length && done != length) status = -5;
    return status;
}

void net_log(const char* line) {
    if (!plat_source_is_dev()) return; /* the log upload exists only on the dev server */
    char url[256];
    snprintf(url, sizeof url, "%s/log", plat_source());
    Http h;
    uint64_t length;
    http_open(&h, url, ORBIS_METHOD_POST, line, strlen(line), &length);
    http_close(&h);
}
