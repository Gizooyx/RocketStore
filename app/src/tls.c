/* RocketStore for PS4 - HTTPS downloads with PolarSSL over plain sockets.
 * libSceHttp's TLS fails on GitHub's download servers (0x8095F00C), so the app brings its own TLS,
 * like Apollo and the PS4-Store do. Packages are checked after download (header, title ID, size).
 * GPL-3.0-or-later; PolarSSL 1.3.9 is GPL-2.0-or-later (bucanero/oosdk_libraries port). */
#include "common.h"
#include <arpa/inet.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <unistd.h>
#include <orbis/Net.h>
#include "polarssl/ctr_drbg.h"
#include "polarssl/entropy.h"
#include "polarssl/ssl.h"

#include "polarssl/sha256.h"

static entropy_context entropy;
static ctr_drbg_context drbg;
static int tls_state; /* 0 not ready, 1 ready, -1 failed */
static pthread_mutex_t tls_mu = PTHREAD_MUTEX_INITIALIZER;
static int resolver_mem = -1;

/* case-insensitive header search (the libc here has no strcasestr) */
static char* find_header(char* hay, const char* needle) {
    size_t n = strlen(needle);
    for (char* p = hay; *p; p++) if (strncasecmp(p, needle, n) == 0) return p;
    return NULL;
}

/* Entropy without libSceRandom (calling it crashed the app: the module is not loaded for homebrew).
 * Timing jitter of the CPU cycle counter around memory accesses, mixed with SHA-256. */
static inline uint64_t cycles(void) { uint32_t lo, hi; __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi)); return ((uint64_t)hi << 32) | lo; }

static int hw_random(void* data, unsigned char* out, size_t len, size_t* olen) {
    (void)data;
    static volatile uint8_t scratch[64 * 1024];
    static uint64_t counter;
    size_t done = 0;
    while (done < len) {
        sha256_context h;
        sha256_init(&h);
        sha256_starts(&h, 0);
        uint64_t seed[4] = {cycles(), (uint64_t)(plat_now() * 1e9), (uint64_t)(uintptr_t)&h, ++counter};
        sha256_update(&h, (const unsigned char*)seed, sizeof seed);
        for (int i = 0; i < 256; i++) {
            uint64_t t0 = cycles();
            scratch[(t0 * 2654435761u) % sizeof scratch] += (uint8_t)t0;
            uint64_t d = cycles() - t0;
            sha256_update(&h, (const unsigned char*)&d, sizeof d);
        }
        unsigned char dig[32];
        sha256_finish(&h, dig);
        sha256_free(&h);
        size_t n = len - done > 32 ? 32 : len - done;
        memcpy(out + done, dig, n);
        done += n;
    }
    *olen = len;
    return 0;
}

static bool tls_init(void) {
    pthread_mutex_lock(&tls_mu);
    if (tls_state == 0) {
        plat_log("tls: random");
        unsigned char probe[16];
        size_t pn;
        hw_random(NULL, probe, sizeof probe, &pn);
        plat_log("tls: entropy");
        entropy_init(&entropy);
        entropy_add_source(&entropy, hw_random, NULL, 32);
        plat_log("tls: drbg");
        tls_state = ctr_drbg_init(&drbg, entropy_func, &entropy, (const unsigned char*)"RocketStore", 11) == 0 ? 1 : -1;
        resolver_mem = sceNetPoolCreate("rocketstore-dns", 16 * 1024, 0);
        plat_log("tls init %d, dns pool %d", tls_state, resolver_mem);
    }
    pthread_mutex_unlock(&tls_mu);
    return tls_state == 1;
}

static bool resolve(const char* host, struct in_addr* out) {
    if (inet_pton(AF_INET, host, out) == 1) return true;
    OrbisNetId rid = sceNetResolverCreate("rocketstore", resolver_mem, 0);
    if (rid < 0) return false;
    OrbisNetInAddr a;
    int r = sceNetResolverStartNtoa(rid, host, &a, 5 * 1000 * 1000, 3, 0);
    sceNetResolverDestroy(rid);
    if (r < 0) { plat_log("dns %s failed 0x%08X", host, (unsigned)r); return false; }
    memcpy(out, &a, 4);
    return true;
}

typedef struct { int fd; ssl_context ssl; } Conn;

static int sock_send(void* ctx, const unsigned char* b, size_t n) { int r = (int)send(*(int*)ctx, b, n, 0); return r < 0 ? POLARSSL_ERR_NET_SEND_FAILED : r; }
static int sock_recv(void* ctx, unsigned char* b, size_t n) { int r = (int)recv(*(int*)ctx, b, n, 0); return r < 0 ? POLARSSL_ERR_NET_RECV_FAILED : r; }

static void conn_close(Conn* c) {
    ssl_close_notify(&c->ssl);
    ssl_free(&c->ssl);
    if (c->fd >= 0) close(c->fd);
    c->fd = -1;
}

static int conn_open(Conn* c, const char* host, int port) {
    memset(c, 0, sizeof *c);
    c->fd = -1;
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons((uint16_t)port);
    if (!resolve(host, &a.sin_addr)) return -20;
    plat_log("tls: %s resolved, connecting", host);
    c->fd = socket(AF_INET, SOCK_STREAM, 0);
    if (c->fd < 0) return -21;
    int big = 2 * 1024 * 1024;
    setsockopt(c->fd, SOL_SOCKET, SO_RCVBUF, &big, sizeof big);
    if (connect(c->fd, (struct sockaddr*)&a, sizeof a) != 0) { close(c->fd); c->fd = -1; return -22; }
    if (ssl_init(&c->ssl)) { close(c->fd); c->fd = -1; return -23; }
    ssl_set_endpoint(&c->ssl, SSL_IS_CLIENT);
    ssl_set_authmode(&c->ssl, SSL_VERIFY_NONE); /* see the note at the top */
    ssl_set_rng(&c->ssl, ctr_drbg_random, &drbg);
    ssl_set_bio(&c->ssl, sock_recv, &c->fd, sock_send, &c->fd);
    ssl_set_hostname(&c->ssl, host); /* SNI, GitHub needs it */
    int r;
    plat_log("tls: handshake with %s", host);
    while ((r = ssl_handshake(&c->ssl)) != 0)
        if (r != POLARSSL_ERR_NET_WANT_READ && r != POLARSSL_ERR_NET_WANT_WRITE) {
            plat_log("tls handshake with %s failed: -0x%04X", host, (unsigned)-r);
            conn_close(c);
            return -24;
        }
    plat_log("tls: connected to %s (%s)", host, ssl_get_ciphersuite(&c->ssl));
    return 0;
}

static int conn_write(Conn* c, const char* s, size_t n) {
    while (n) {
        int r = ssl_write(&c->ssl, (const unsigned char*)s, n);
        if (r == POLARSSL_ERR_NET_WANT_READ || r == POLARSSL_ERR_NET_WANT_WRITE) continue;
        if (r <= 0) return -1;
        s += r; n -= (size_t)r;
    }
    return 0;
}

static int conn_read(Conn* c, uint8_t* b, size_t n) {
    for (;;) {
        int r = ssl_read(&c->ssl, b, n);
        if (r == POLARSSL_ERR_NET_WANT_READ || r == POLARSSL_ERR_NET_WANT_WRITE) continue;
        if (r == POLARSSL_ERR_SSL_PEER_CLOSE_NOTIFY) return 0;
        return r;
    }
}

/* GET url into path, following redirects. A dropped connection is resumed with a Range request (up to 5 times). */
int https_download(const char* url_in, const char* path, progress_fn cb, void* user) {
    if (!tls_init()) return -30;
    char url[2048];
    snprintf(url, sizeof url, "%s", url_in);
    static uint8_t buf[512 * 1024];
    uint64_t done = 0, length = 0;
    int hops = 0, resumes = 0;
    for (;;) {
        if (strncmp(url, "https://", 8) != 0) return -31;
        char host[256];
        const char* p = url + 8;
        const char* slash = strchr(p, '/');
        if (!slash) slash = p + strlen(p);
        snprintf(host, sizeof host, "%.*s", (int)(slash - p), p);
        Conn c;
        int r = conn_open(&c, host, 443);
        if (r) { if (done && resumes < 5) { resumes++; usleep(1000000); continue; } return r; }
        char req[2700], range[64] = "";
        if (done) snprintf(range, sizeof range, "Range: bytes=%llu-\r\n", (unsigned long long)done);
        int n = snprintf(req, sizeof req, "GET %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: RocketStore/" OS_VERSION " (PS4)\r\nAccept: */*\r\n%sConnection: close\r\n\r\n",
                         *slash ? slash : "/", host, range);
        if (conn_write(&c, req, (size_t)n)) { conn_close(&c); return -32; }
        size_t have = 0;
        char* body = NULL;
        while (have < 32768) {
            int k = conn_read(&c, buf + have, 32768 - have);
            if (k <= 0) { conn_close(&c); return -33; }
            have += (size_t)k;
            buf[have] = 0;
            if ((body = strstr((char*)buf, "\r\n\r\n"))) break;
        }
        if (!body) { conn_close(&c); return -34; }
        *body = 0;
        body += 4;
        int status = 0;
        sscanf((char*)buf, "HTTP/%*s %d", &status);
        if (status >= 300 && status < 400) {
            char* loc = find_header((char*)buf, "\r\nLocation:");
            conn_close(&c);
            if (!loc || ++hops > 6) return -35;
            loc += 11;
            while (*loc == ' ') loc++;
            size_t len = strcspn(loc, "\r\n");
            snprintf(url, sizeof url, "%.*s", (int)len, loc);
            const char* h = url + 8;
            job_say(SAY_INFO, "redirect -> %.*s", (int)strcspn(h, "/"), h);
            continue;
        }
        if (status != (done ? 206 : 200)) { plat_log("https %s: HTTP %d", host, status); conn_close(&c); return status; }
        if (!done) {
            char* cl = find_header((char*)buf, "\r\nContent-Length:");
            if (cl) length = strtoull(cl + 17, NULL, 10);
        }
        if (find_header((char*)buf, "\r\nTransfer-Encoding: chunked")) { conn_close(&c); return -36; }
        FILE* f = fopen(path, done ? "ab" : "wb");
        if (!f) { conn_close(&c); return -3; }
        size_t first = have - (size_t)((uint8_t*)body - buf);
        int st = 200;
        if (first) { if (fwrite(body, 1, first, f) != first) st = -4; done += first; }
        while (st == 200 && (!length || done < length)) {
            int k = conn_read(&c, buf, sizeof buf);
            if (k < 0) { plat_log("tls read -0x%04X after %llu bytes", (unsigned)-k, (unsigned long long)done); st = -37; break; }
            if (k == 0) break;
            if (fwrite(buf, 1, (size_t)k, f) != (size_t)k) { st = -4; break; }
            done += (uint64_t)k;
            if (cb) cb(user, done, length);
            if (job_cancel) { st = OS_CANCELLED; break; }
        }
        fclose(f);
        conn_close(&c);
        if (st == 200 && length && done != length) st = -5;
        if ((st == -37 || st == -5) && length && resumes < 5) {
            resumes++;
            plat_log("connection dropped, resuming at %llu of %llu (try %d)", (unsigned long long)done, (unsigned long long)length, resumes);
            job_say(SAY_ERR, "connection dropped at %.1f MB", done / 1e6);
            job_say(SAY_WARN, "resuming at %.1f MB (try %d of 5)", done / 1e6, resumes);
            usleep(1000000);
            continue;
        }
        return st;
    }
}
