/* RocketStore for PS4: catalog, library, install from GitHub. GPL-3.0-or-later. */
#include "common.h"
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#include <orbis/libkernel.h>
#include <orbis/Rtc.h>
#include <stdarg.h>
#include "polarssl/sha256.h"

/* ---------------------------------------------------------------- colours: set by apply_theme() in ui.inc */
static uint32_t C_BG, C_SIDE, C_LINE, C_CARD, C_CARD2, C_TEXT, C_DIM, C_MUTED, C_ACCENT, C_OK, C_UP, C_WARN, C_STAR;

enum { PAD_CROSS = 0, PAD_CIRCLE, PAD_SQUARE, PAD_TRIANGLE, PAD_L1, PAD_R1, PAD_OPTIONS = 9, PAD_UP = 13, PAD_DOWN, PAD_LEFT, PAD_RIGHT };
enum { ST_GET, ST_INSTALLED, ST_UPDATE };
enum { V_BOOT, V_DISCOVER, V_APPS, V_LIBRARY, V_SETTINGS, V_COUNT };

typedef struct {
    char id[16], name[96], repo[96], status[16], release[40], app_ver[16], category[40], desc[420], url[400], published[12], fw[8], langs[32], sha256[68];
    int stars, hidden, state, inst;      /* inst: index into installed[] or -1 */
    uint64_t size;
    Img* surf[2];                 /* decoded icons (176, 256), turned into textures on the main thread */
    Img* icon[2];
    int want[2], tried[2];
} App;

typedef struct { char id[16], title[128], ver[16]; int app; Img* surf; Img* icon; int want, tried; } LibRow;

static App* apps; static int napps;
static Installed installed[512]; static int ninst;
static LibRow lib[512]; static int nlib;
static int discover[64], ndiscover, all_list[1024], nall, filter;   /* filter: 0 shown, 1 verified only, 2 everything */
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;

static volatile int load_stage;          /* 0 loading, 1 catalog, 2 installed, 3 done, -1 error */
static char load_error[160];
static int view = V_BOOT, sel[V_COUNT], scroll_target[V_COUNT];
static float scroll[V_COUNT];
static char query[200];
static int detail = -1, confirm_unverified;
static char toast[160]; static double toast_until;

/* install job */
typedef struct { int app; volatile int step, running, finished; volatile uint64_t done, total; char error[160]; } Job;
static Job job = {.app = -1};
static int queue[64], nqueue;

/* ---------------------------------------------------------------- helpers */
static bool is_verified(const App* a) { return !strcmp(a->status, "verified"); }
static void show_toast(const char* s) { snprintf(toast, sizeof toast, "%s", s); toast_until = plat_now() + 4; }

static int ver_cmp(const char* a, const char* b) {
    while (*a || *b) {
        while (*a && (*a < '0' || *a > '9')) a++;
        while (*b && (*b < '0' || *b > '9')) b++;
        long x = strtol(a, (char**)&a, 10), y = strtol(b, (char**)&b, 10);
        if (x != y) return x < y ? -1 : 1;
        if (!*a && !*b) break;
    }
    return 0;
}

static bool is_game_id(const char* id) {
    static const char* pre[] = {"CUSA", "PCSA", "PCSE", "PLAS", "PCAS", "PCJS", "SLUS", "SLES", "SCES", "SCUS", "SLPM", "SLPS", "NPXS", "PPSA"};
    for (size_t i = 0; i < sizeof pre / sizeof pre[0]; i++) if (strncmp(id, pre[i], 4) == 0) return true;
    return false;
}

static float clamp01(float x) { return x < 0 ? 0 : x > 1 ? 1 : x; }
static float ease_out(float t) { t = clamp01(t); return 1 - (1 - t) * (1 - t) * (1 - t); }
static float ease_back(float t) { t = clamp01(t); float c = 1.7f; return 1 + (c + 1) * powf(t - 1, 3) + c * powf(t - 1, 2); }
static Col fade(uint32_t hex, float a) { return rgba(hex, (uint8_t)(255 * clamp01(a))); }
static const uint32_t TILE_COLS[] = {0x2B4BB8, 0x7A3FD1, 0xC2410C, 0x0E7490, 0xB91C5C, 0x0F766E, 0x1D4ED8, 0x9A3412};

static void fmt_size(uint64_t b, char* out, size_t n) {
    if (b >= 1000000000ull) snprintf(out, n, "%.1f GB", b / 1e9);
    else snprintf(out, n, "%.0f MB", b / 1e6 < 1 ? 1 : b / 1e6);
}

/* ---------------------------------------------------------------- data */
static void build_views(void);
static void compute_states(void) {
    for (int i = 0; i < napps; i++) {
        App* a = &apps[i];
        a->inst = -1; a->state = ST_GET;
        for (int k = 0; k < ninst; k++) {
            if (strcmp(installed[k].title_id, a->id) != 0) continue;
            a->inst = k;
            int c = ver_cmp(a->app_ver, installed[k].app_ver);
            a->state = c > 0 ? ST_UPDATE : ST_INSTALLED;
        }
    }
    nlib = 0;
    for (int k = 0; k < ninst && nlib < 512; k++) {
        if (is_game_id(installed[k].title_id)) continue;
        LibRow* r = &lib[nlib];
        Img* keep_png = NULL; Img* keep_icon = NULL;
        if (strcmp(r->id, installed[k].title_id) == 0) { keep_png = r->surf; keep_icon = r->icon; }
        memset(r, 0, sizeof *r);
        snprintf(r->id, sizeof r->id, "%s", installed[k].title_id);
        snprintf(r->title, sizeof r->title, "%s", installed[k].title[0] ? installed[k].title : installed[k].title_id);
        snprintf(r->ver, sizeof r->ver, "%s", installed[k].app_ver);
        r->surf = keep_png; r->icon = keep_icon; r->tried = keep_icon != NULL || keep_png != NULL;
        r->app = -1;
        for (int i = 0; i < napps; i++) if (apps[i].inst == k) r->app = i;
        nlib++;
    }
    /* updates first, then by name */
    for (int i = 1; i < nlib; i++)
        for (int j = i; j > 0; j--) {
            LibRow *x = &lib[j - 1], *y = &lib[j];
            int ux = x->app >= 0 && apps[x->app].state == ST_UPDATE, uy = y->app >= 0 && apps[y->app].state == ST_UPDATE;
            if (ux > uy || (ux == uy && strcasecmp(x->title, y->title) <= 0)) break;
            LibRow t = *x; *x = *y; *y = t;
        }
}

static int by_stars(const void* a, const void* b) { return apps[*(const int*)b].stars - apps[*(const int*)a].stars; }

static void build_lists(void) {
    ndiscover = 0;
    for (int i = 0; i < napps && ndiscover < 64; i++) if (is_verified(&apps[i])) discover[ndiscover++] = i;
    qsort(discover, ndiscover, sizeof(int), by_stars);
    if (ndiscover > 48) ndiscover = 48;
    nall = 0;
    for (int i = 0; i < napps && nall < 1024; i++) {
        App* a = &apps[i];
        if (filter == 0 && a->hidden) continue;
        if (filter == 1 && !is_verified(a)) continue;
        all_list[nall++] = i;
    }
    qsort(all_list, nall, sizeof(int), by_stars);
}

static void parse_catalog(char* txt) {
    int cap = 512;
    apps = calloc(cap, sizeof(App));
    for (char* line = strtok(txt, "\n"); line; line = strtok(NULL, "\n")) {
        char* f[16] = {0};
        int k = 0;
        for (char* p = line; k < 16; k++) {
            f[k] = p;
            char* t = strchr(p, '\t');
            if (!t) { k++; break; }
            *t = 0; p = t + 1;
        }
        if (k < 9 || strlen(f[0]) != 9) continue;
        if (napps == cap) { cap *= 2; apps = realloc(apps, cap * sizeof(App)); memset(apps + napps, 0, (cap - napps) * sizeof(App)); }
        App* a = &apps[napps++];
        snprintf(a->id, sizeof a->id, "%s", f[0]);
        snprintf(a->name, sizeof a->name, "%s", f[1]);
        snprintf(a->repo, sizeof a->repo, "%s", f[2]);
        a->stars = atoi(f[3]);
        snprintf(a->status, sizeof a->status, "%s", f[4]);
        a->hidden = atoi(f[5]);
        snprintf(a->release, sizeof a->release, "%s", f[6]);
        snprintf(a->app_ver, sizeof a->app_ver, "%s", f[7]);
        a->size = strtoull(f[8], NULL, 10);
        if (f[9]) snprintf(a->category, sizeof a->category, "%s", f[9]);
        if (f[10]) snprintf(a->desc, sizeof a->desc, "%s", f[10]);
        if (f[11]) snprintf(a->url, sizeof a->url, "%s", f[11]);
        if (f[12]) snprintf(a->published, sizeof a->published, "%s", f[12]);
        if (f[13]) snprintf(a->fw, sizeof a->fw, "%s", f[13]);
        if (f[14]) snprintf(a->langs, sizeof a->langs, "%s", f[14]);
        if (f[15]) snprintf(a->sha256, sizeof a->sha256, "%s", f[15]);
    }
}

static bool catalog_offline; /* started from the saved catalog copy */
static int self_app = -1;      /* RocketStore's own catalog entry, when it is newer than this build */
static bool update_ask;        /* the update dialog is open */
/* Reads the installed apps again and updates every view. With app >= 0, returns whether that
 * app is listed with its catalog version yet. */
static bool refresh_installed(int app) {
    int n = plat_scan_installed(installed, 512);
    for (int i = 0; i < n; i++) /* after a self-update the package is older than the program that runs */
        if (!strcmp(installed[i].title_id, OS_TITLE_ID)) snprintf(installed[i].app_ver, sizeof installed[i].app_ver, "%s", OS_SFO_VERSION);
    bool seen = false;
    for (int i = 0; app >= 0 && i < n; i++)
        if (!strcmp(installed[i].title_id, apps[app].id) && (!apps[app].app_ver[0] || !strcmp(installed[i].app_ver, apps[app].app_ver))) seen = true;
    pthread_mutex_lock(&mu);
    ninst = n;
    compute_states();
    build_lists();
    build_views();
    pthread_mutex_unlock(&mu);
    return seen;
}

static void* loader(void* arg) {
    (void)arg;
    char url[256];
    snprintf(url, sizeof url, "%s/catalog.txt", plat_source());
    uint8_t* txt;
    size_t len;
    int st = net_get(url, &txt, &len);
    if (st != 200) st = net_get(url, &txt, &len); /* one more try: the network here drops now and then */
    if (st == 200) { /* keep a copy, so the store still opens when the server can't be reached */
        FILE* f = fopen(OS_DATA_DIR "/catalog.txt", "wb");
        if (f) { fwrite(txt, 1, len, f); fclose(f); }
    } else if ((len = plat_read_file(OS_DATA_DIR "/catalog.txt", &txt))) {
        plat_log("catalog server not reachable (%d), using the saved copy", st);
        catalog_offline = true;
    } else {
        snprintf(load_error, sizeof load_error, "Catalog not reachable (%d) at %s. Check the network connection.", st, plat_source());
        plat_log("%s", load_error);
        load_stage = -1;
        return NULL;
    }
    pthread_mutex_lock(&mu);
    parse_catalog((char*)txt);
    pthread_mutex_unlock(&mu);
    free(txt);
    plat_log("catalog: %d apps", napps);
    for (int i = 0; i < napps; i++)
        if (!strcmp(apps[i].id, OS_TITLE_ID) && apps[i].app_ver[0] && strcmp(apps[i].app_ver, OS_SFO_VERSION) > 0) {
            self_app = i;
            plat_log("RocketStore update: %s (this is %s)", apps[i].release, OS_VERSION);
        }
    load_stage = 1;
    refresh_installed(-1);
    load_stage = 3;
    char line[160];
    snprintf(line, sizeof line, "RocketStore %s started: %d catalog apps, %d installed", OS_VERSION, napps, ninst);
    net_log(line);
    return NULL;
}

/* release notes of the app in the details window, loaded when it opens */
static char cl_id[16], cl_text[1300];
static volatile int cl_state; /* 0 none, 1 loading, 2 ready */
static void* changelog_run(void* arg) {
    char id[16], url[200];
    snprintf(id, sizeof id, "%s", (const char*)arg);
    snprintf(url, sizeof url, "%s/changelog/%s.txt", plat_source(), id);
    uint8_t* txt = NULL; size_t len = 0;
    int st = net_get(url, &txt, &len);
    if (!strcmp(id, cl_id)) {
        snprintf(cl_text, sizeof cl_text, "%.*s", st == 200 && txt ? (int)len : 0, txt ? (char*)txt : "");
        cl_state = 2;
    }
    free(txt);
    return NULL;
}
static void load_changelog(int app) {
    if (app < 0 || (cl_state && !strcmp(cl_id, apps[app].id))) return;
    snprintf(cl_id, sizeof cl_id, "%s", apps[app].id);
    cl_text[0] = 0; cl_state = 1;
    pthread_t th; pthread_create(&th, NULL, changelog_run, cl_id); pthread_detach(th);
}

/* uninstall, in its own thread: the system needs a few seconds */
static char un_id[16], un_title[128];
static volatile int un_running;
static void* uninstall_run(void* arg) {
    (void)arg;
    int r = plat_uninstall(un_id);
    char m[200];
    if (r) snprintf(m, sizeof m, "Could not uninstall %s (0x%08X)", un_title, (unsigned)r);
    else snprintf(m, sizeof m, "%s uninstalled", un_title);
    refresh_installed(-1);
    show_toast(m);
    un_running = 0;
    return NULL;
}

/* Icons: one icon pack for the whole catalog, cached on the PS4 and only downloaded again when it changes.
 * Two worker threads decode it; the main thread only turns finished surfaces into textures. */
static volatile bool dirty = true;
static uint8_t* pack; static size_t pack_len; static uint32_t pack_count;

static int find_app(const char* id) {
    for (int i = 0; i < napps; i++) if (strcmp(apps[i].id, id) == 0) return i;
    return -1;
}

static bool load_pack(void) {
    char url[256], ver[64] = {0};
    uint8_t* b; size_t n;
    snprintf(url, sizeof url, "%s/icons.ver", plat_source());
    if (net_get(url, &b, &n) == 200) { snprintf(ver, sizeof ver, "%.*s", (int)(n < 63 ? n : 63), (char*)b); free(b); }
    uint8_t* have; size_t hn = plat_read_file(OS_DATA_DIR "/icons.ver", &have);
    bool fresh = ver[0] && hn == strlen(ver) && memcmp(have, ver, hn) == 0;
    if (hn) free(have);
    double t0 = plat_now();
    if (!fresh && ver[0]) {
        snprintf(url, sizeof url, "%s/icons.pack", plat_source());
        if (net_download(url, OS_DATA_DIR "/icons.pack.part", NULL, NULL) == 200) {
            rename(OS_DATA_DIR "/icons.pack.part", OS_DATA_DIR "/icons.pack");
            FILE* f = fopen(OS_DATA_DIR "/icons.ver", "wb");
            if (f) { fwrite(ver, 1, strlen(ver), f); fclose(f); }
        }
    }
    pack_len = plat_read_file(OS_DATA_DIR "/icons.pack", &pack);
    if (pack_len < 8 || memcmp(pack, "OSIP", 4)) { plat_log("icon pack missing"); return false; }
    memcpy(&pack_count, pack + 4, 4);
    plat_log("icon pack: %u icons, %zu KB, %s in %.2f s", pack_count, pack_len / 1024, fresh ? "from cache" : "downloaded", plat_now() - t0);
    return true;
}

static void* pack_decoder(void* arg) {
    int part = (int)(intptr_t)arg;
    double t0 = plat_now();
    for (uint32_t k = part; k < pack_count; k += 2) {
        const uint8_t* e = pack + 8 + k * 20;
        char id[13] = {0};
        memcpy(id, e, 12);
        uint32_t off, len;
        memcpy(&off, e + 12, 4); memcpy(&len, e + 16, 4);
        int i = find_app(id);
        if (i < 0 || (size_t)off + len > pack_len) continue;
        Img* sf = gfx_decode(pack + off, len, 176);
        pthread_mutex_lock(&mu);
        apps[i].surf[0] = sf;
        pthread_mutex_unlock(&mu);
    }
    if (part == 0) plat_log("icons decoded in %.2f s", plat_now() - t0);
    return NULL;
}

static void* icon_worker(void* arg) {
    (void)arg;
    while (load_stage < 1) sceKernelUsleep(20000);
    bool packed = load_pack();
    if (packed) {
        for (int i = 0; i < napps; i++) apps[i].tried[0] = 1; /* apps without an icon in the pack keep the letter tile */
        pthread_t th;
        pthread_create(&th, NULL, pack_decoder, (void*)(intptr_t)1);
        pack_decoder((void*)(intptr_t)0);
        pthread_join(th, NULL);
    }
    static const int px[2] = {176, 256};
    for (;;) {
        int found = 0;
        for (int i = 0; i < napps; i++)
            for (int s = 0; s < 2; s++) {
                App* a = &apps[i];
                if (!a->want[s] || a->tried[s]) continue;
                a->tried[s] = 1; found = 1;
                char url[256];
                snprintf(url, sizeof url, "%s/icon/%s.png", plat_source(), a->id);
                uint8_t* b; size_t n;
                if (net_get(url, &b, &n) == 200) {
                    Img* sf = gfx_decode(b, n, px[s]);
                    free(b);
                    pthread_mutex_lock(&mu); a->surf[s] = sf; pthread_mutex_unlock(&mu);
                }
            }
        for (int i = 0; i < nlib && load_stage >= 3; i++) {
            LibRow* r = &lib[i];
            if (!r->want || r->tried || r->app >= 0) continue;
            r->tried = 1; found = 1;
            char p[128];
            snprintf(p, sizeof p, "/user/appmeta/%s/icon0.png", r->id);
            uint8_t* b; size_t n = plat_read_file(p, &b);
            if (n) {
                Img* sf = gfx_decode(b, n, 44);
                free(b);
                pthread_mutex_lock(&mu); r->surf = sf; pthread_mutex_unlock(&mu);
            }
        }
        if (!found) sceKernelUsleep(30000);
    }
    return NULL;
}

static void icons_to_textures(void) {
    int budget = 48;
    pthread_mutex_lock(&mu);
    for (int i = 0; i < napps && budget > 0; i++)
        for (int s = 0; s < 2; s++)
            if (apps[i].surf[s] && !apps[i].icon[s]) {
                apps[i].icon[s] = gfx_texture(apps[i].surf[s]);
                apps[i].surf[s] = NULL; budget--; dirty = true;
            }
    for (int i = 0; i < nlib && budget > 0; i++)
        if (lib[i].surf && !lib[i].icon) { lib[i].icon = gfx_texture(lib[i].surf); lib[i].surf = NULL; budget--; dirty = true; }
    pthread_mutex_unlock(&mu);
}

/* ---------------------------------------------------------------- install job */
static void job_progress(void* user, uint64_t done, uint64_t total) { (void)user; if (job.step == 0) job.step = 1; job.done = done; job.total = total; }

/* install log shown in the details window: the last lines of the running (or last) job */
#define SAY_LINES 8
static struct { char text[120]; char time[10]; int kind; } say_buf[SAY_LINES];
static int say_count;
static pthread_mutex_t say_mu = PTHREAD_MUTEX_INITIALIZER;
void job_say(int kind, const char* fmt, ...) {
    if (!job.running) return;
    TimeTable tt;
    char ts[10] = "";
    if (sceRtcGetCurrentClockLocalTime(&tt) == 0) snprintf(ts, sizeof ts, "%02d:%02d:%02d", tt.hour, tt.minute, tt.second);
    pthread_mutex_lock(&say_mu);
    if (say_count == SAY_LINES) { memmove(say_buf, say_buf + 1, sizeof say_buf[0] * (SAY_LINES - 1)); say_count--; }
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(say_buf[say_count].text, sizeof say_buf[0].text, fmt, ap);
    va_end(ap);
    snprintf(say_buf[say_count].time, sizeof say_buf[0].time, "%s", ts);
    say_buf[say_count++].kind = kind;
    pthread_mutex_unlock(&say_mu);
    dirty = true;
}

/* SHA-256 of a file as lowercase hex; progress in job.done */
static bool file_sha256(const char* path, char hex[65]) {
    hex[0] = 0;
    FILE* f = fopen(path, "rb");
    if (!f) return false;
    static unsigned char buf[1 << 20];
    unsigned char dig[32];
    sha256_context h;
    sha256_init(&h); sha256_starts(&h, 0);
    size_t r;
    job.done = 0;
    while ((r = fread(buf, 1, sizeof buf, f)) > 0) { sha256_update(&h, buf, r); job.done += r; }
    fclose(f);
    sha256_finish(&h, dig); sha256_free(&h);
    for (int i = 0; i < 32; i++) sprintf(hex + 2 * i, "%02x", dig[i]);
    return true;
}

/* Self-update: download the new program described in the catalog's self.txt, check it, put it into
 * OS_BIN_DIR and start RocketStore again, which then runs it. */
static void self_update_run(void) {
    char url[400], sha[68], ver[16], tmp[160];
    unsigned long long size = 0;
    uint8_t* txt = NULL; size_t len = 0;
    snprintf(url, sizeof url, "%s/self.txt", plat_source());
    int st = net_get(url, &txt, &len);
    url[0] = 0;
    if (st == 200 && txt && sscanf((char*)txt, "%15[^\t]\t%399[^\t]\t%67[^\t]\t%llu", ver, url, sha, &size) == 4) {}
    else url[0] = 0;
    free(txt);
    if (!url[0] || strncmp(url, "https://github.com/", 19) != 0) { snprintf(job.error, sizeof job.error, "No update file published for this version"); return; }
    plat_log("self-update: %s from %s (%llu bytes)", ver, url, size);
    job_say(SAY_INFO, "downloading RocketStore %s", ver);
    mkdir(OS_BIN_DIR, 0777);
    snprintf(tmp, sizeof tmp, OS_BIN_DIR "/eboot.new");
    job.step = 1; job.total = size;
    st = net_download(url, tmp, job_progress, NULL);
    if (st != 200) { snprintf(job.error, sizeof job.error, "Download failed (0x%08X)", (unsigned)st); unlink(tmp); return; }
    job.step = 2;
    job_say(SAY_INFO, "checking SHA-256 …");
    char got[65];
    if (!file_sha256(tmp, got) || strcmp(got, sha)) {
        plat_log("self-update sha256: got %s, expected %s", got, sha);
        snprintf(job.error, sizeof job.error, "Checksum does not match the GitHub release");
        unlink(tmp); return;
    }
    job_say(SAY_OK, "SHA-256 matches the GitHub release");
    job.step = 3;
    unlink(OS_BIN_DIR "/eboot.bin");
    if (rename(tmp, OS_BIN_DIR "/eboot.bin") != 0) { snprintf(job.error, sizeof job.error, "Could not save the update"); unlink(tmp); return; }
    FILE* f = fopen(OS_BIN_DIR "/version.txt", "w");
    if (f) { fputs(ver, f); fclose(f); }
    plat_log("self-update: %s saved", ver);
    job_say(SAY_OK, "RocketStore %s saved, starting it", ver);
    job.step = 5;
}

static void* job_run(void* arg) {
    (void)arg;
    App* a = &apps[job.app];
    char path[160], line[256];
    snprintf(path, sizeof path, OS_TMP_DIR "/%s.pkg", a->id);
    job.step = 0; job.done = 0; job.total = a->size;
    if (!strcmp(a->id, OS_TITLE_ID)) { self_update_run(); goto out; }
    /* 0 connect, 1 download: straight from the GitHub release (HTTPS, redirects followed by libSceHttp) */
    if (strncmp(a->url, "https://github.com/", 19) != 0) { snprintf(job.error, sizeof job.error, "No GitHub package URL"); goto out; }
    double t0 = plat_now();
    plat_log("download %s", a->url);
    job_say(SAY_INFO, "connecting to github.com …");
    job_say(SAY_INFO, "downloading %.1f MB", a->size / 1e6);
    int st = net_download(a->url, path, job_progress, NULL);
    double secs = plat_now() - t0;
    plat_log("download %s: status %d (0x%08X), %llu bytes in %.1f s (%.2f MB/s)", a->id, st, (unsigned)st, (unsigned long long)job.done, secs,
             secs > 0 ? job.done / secs / 1e6 : 0);
    if (st != 200) { snprintf(job.error, sizeof job.error, "Download failed (0x%08X)", (unsigned)st); unlink(path); goto out; }
    job_say(SAY_OK, "download complete in %.1f s (%.1f MB/s)", secs, secs > 0 ? job.done / secs / 1e6 : 0);
    job_say(SAY_INFO, "checking package …");
    /* 2: check the package header */
    job.step = 2;
    {
        FILE* f = fopen(path, "rb");
        uint8_t h[0x64] = {0};
        size_t r = f ? fread(h, 1, sizeof h, f) : 0;
        if (f) fclose(f);
        char cid[40] = {0};
        memcpy(cid, h + 0x40, 36);
        /* stat() reports wrong sizes here (struct layout differs on the PS4), so the size is measured with fseeko */
        int sr = -1;
        uint64_t have = 0;
        FILE* fs = fopen(path, "rb");
        if (fs) { if (fseeko(fs, 0, SEEK_END) == 0) { have = (uint64_t)ftello(fs); sr = 0; } fclose(fs); }
        const char* why = r != sizeof h ? "header unreadable" : memcmp(h, "\x7f" "CNT", 4) ? "not a PS4 package" : !strstr(cid, a->id) ? "wrong title ID" : NULL;
        if (!why && sr == 0 && have != a->size) why = "wrong size";
        plat_log("check %s: read %zu, cid '%s', stat %d size %llu (expected %llu), downloaded %llu", a->id, r, cid, sr,
                 (unsigned long long)have, (unsigned long long)a->size, (unsigned long long)job.done);
        if (why) {
            snprintf(job.error, sizeof job.error, "Package check failed: %s", why);
            snprintf(line, sizeof line, "check %s: read %zu cid '%s' stat %d size %llu expected %llu downloaded %llu", a->id, r, cid, sr,
                     (unsigned long long)have, (unsigned long long)a->size, (unsigned long long)job.done);
            net_log(line);
            unlink(path); goto out;
        }
        job_say(SAY_OK, "package ok: %.17s, %.1f MB", cid, have / 1e6);
    }
    if (a->sha256[0]) {
        job_say(SAY_INFO, "checking SHA-256 …");
        char got[65];
        double th = plat_now();
        job.total = a->size;
        if (!file_sha256(path, got) || strcmp(got, a->sha256)) {
            plat_log("sha256 %s: got %s, expected %s", a->id, got, a->sha256);
            snprintf(job.error, sizeof job.error, "Checksum does not match the GitHub release");
            unlink(path); goto out;
        }
        plat_log("sha256 %s ok in %.1f s", a->id, plat_now() - th);
        job_say(SAY_OK, "SHA-256 matches the GitHub release");
    } else {
        job_say(SAY_WARN, "no SHA-256 published for this release");
    }
    /* 3: install, the platform layer deletes the file afterwards (4) */
    job.step = 3; job.done = 0; job.total = 0;
    job_say(SAY_INFO, "handing over to the PS4 installer …");
    int ret = plat_install_pkg(path, a->name, job_progress, NULL);
    if (ret) { snprintf(job.error, sizeof job.error, "Install failed (0x%08X)", (unsigned)ret); goto out; }
    job_say(SAY_OK, "installed %s %s", a->name, a->app_ver[0] ? a->app_ver : a->release);
    job.step = 4;
    unlink(path);
    job_say(SAY_INFO, "deleted the .pkg");
    job.step = 5;
    /* the system writes the app's info a moment after the installer reports 100 %: wait for it (max 30 s) */
    for (int t = 0; t < 60 && !refresh_installed(job.app); t++) sceKernelUsleep(500000);
out:
    if (job.error[0]) job_say(SAY_ERR, "%s", job.error);
    else job_say(SAY_OK, "done");
    snprintf(line, sizeof line, "install %s %s: %s", a->id, a->release, job.error[0] ? job.error : "ok");
    plat_log("%s", line);
    net_log(line);
    job.finished = 1;
    job.running = 0;
    return NULL;
}

static void start_job(int app) {
    if (job.running) return;
    memset(&job, 0, sizeof job);
    say_count = 0;
    job.app = app; job.running = 1;
    pthread_t th;
    pthread_attr_t at; /* TLS handshakes (RSA, elliptic curves) need far more stack than the small default */
    pthread_attr_init(&at);
    pthread_attr_setstacksize(&at, 2 * 1024 * 1024);
    pthread_create(&th, &at, job_run, NULL);
    pthread_attr_destroy(&at);
}

static void enqueue(int app) {
    for (int i = 0; i < nqueue; i++) if (queue[i] == app) return;
    if (job.running && job.app == app) return;
    if (nqueue < 64) queue[nqueue++] = app;
}

static void job_tick(void) {
    if (job.finished) {
        job.finished = 0;
        char m[200];
        App* a = &apps[job.app];
        if (!job.error[0] && job.app == self_app) {
            plat_restart();
            snprintf(m, sizeof m, "RocketStore %s installed. Close and start it again.", a->release);
            self_app = -1;
            show_toast(m);
            return;
        }
        if (job.error[0]) snprintf(m, sizeof m, "%s: %s", a->name, job.error);
        else snprintf(m, sizeof m, "%s %s installed", a->name, a->release);
        show_toast(m);
    }
    if (!job.running && nqueue) {
        int a = queue[0];
        memmove(queue, queue + 1, (--nqueue) * sizeof(int));
        start_job(a);
    }
}

#include "ui.inc"

int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);
    if (!gfx_init()) { for (;;) sceKernelUsleep(1000000); }  /* fonts come from /app0, so before the jailbreak */
    audio_load();                                             /* the music too */
    bool jb = plat_init();
    plat_start_newer_program();
    load_settings();
    net_init();
    if (!jb) plat_log("warning: jailbreak failed, the library and installs will not work");
    audio_start();
    SDL_Joystick* pad = SDL_NumJoysticks() > 0 ? SDL_JoystickOpen(0) : NULL;
    if (!pad) plat_log("no controller");
    pthread_t th;
    pthread_create(&th, NULL, loader, NULL);
    pthread_create(&th, NULL, icon_worker, NULL);
    boot_t0 = plat_now();

    int held = -1; double held_next = 0;
    for (;;) {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            dirty = true;
            if (ev.type == SDL_JOYBUTTONDOWN) {
                button(ev.jbutton.button);
                if (ev.jbutton.button >= PAD_UP && ev.jbutton.button <= PAD_RIGHT) { held = ev.jbutton.button; held_next = plat_now() + 0.35; }
            } else if (ev.type == SDL_JOYBUTTONUP && ev.jbutton.button == held) held = -1;
            else if (ev.type == SDL_JOYAXISMOTION && ev.jaxis.axis <= 1) {
                static int last[2];
                int v = ev.jaxis.value > 16000 ? 1 : ev.jaxis.value < -16000 ? -1 : 0;
                if (v != last[ev.jaxis.axis]) {
                    last[ev.jaxis.axis] = v;
                    if (v) button(ev.jaxis.axis == 0 ? (v > 0 ? PAD_RIGHT : PAD_LEFT) : (v > 0 ? PAD_DOWN : PAD_UP));
                }
            }
        }
        if (held >= 0 && plat_now() >= held_next) { button(held); held_next = plat_now() + 0.09; dirty = true; }
        icons_to_textures();
        job_tick();
        poll_keyboard();
        if (view == V_BOOT) {
            /* the start animation should run smoothly: note every frame that took too long */
            static double last_boot_frame;
            double b0 = plat_now();
            draw_boot();
            double gap = b0 - last_boot_frame, took = plat_now() - b0;
            if (last_boot_frame > 0 && (gap > 0.025 || took > 0.025))
                plat_log("boot: slow frame at %.2f s (gap %.0f ms, draw %.0f ms)", b0 - boot_t0, gap * 1000, took * 1000);
            last_boot_frame = b0;
            continue;
        }
        /* only draw when something changed: the software renderer is slow, and idle frames would steal CPU from the icon decoders */
        double now = plat_now();
        static double last_job_draw, last_toast_state, last_clock;
        if (now - last_clock > 20 || (view == V_SETTINGS && now - last_clock > 0.12)) { last_clock = now; dirty = true; }
        if ((job.running || kb_open) && now - last_job_draw > 0.25) { last_job_draw = now; dirty = true; } /* progress, cursor blink */
        double toast_state = now < toast_until ? 1 : 0;
        if (toast_state != last_toast_state) { last_toast_state = toast_state; dirty = true; }
        static int last_cl;
        if (cl_state != last_cl) { last_cl = cl_state; dirty = true; } /* release notes arrived */
        for (int v = 0; v < V_COUNT; v++) {
            if (fabsf(scroll_target[v] - scroll[v]) > 0.5f) dirty = true;
            else scroll[v] = (float)scroll_target[v];
        }
        if (!dirty) { sceKernelUsleep(8000); continue; }
        dirty = false;
        static int frames; static double draw_time, report_at;
        double f0 = plat_now();
        gfx_begin(rgb(C_BG));
        pthread_mutex_lock(&mu);
        if (view == V_DISCOVER) draw_discover();
        else if (view == V_APPS) draw_apps();
        else if (view == V_LIBRARY) draw_library();
        else draw_settings();
        if (detail >= 0) draw_detail();
        if (kb_open) draw_keyboard();
        if (un_ask >= 0) draw_uninstall();
        if (update_ask) draw_update();
        pthread_mutex_unlock(&mu);
        if (cfg.theme == 1) gfx_scanlines();
        gfx_end();
        frames++; draw_time += plat_now() - f0;
        if (now > report_at) {
            if (frames) plat_log("draw: %d frames, %.1f ms per frame", frames, draw_time * 1000 / frames);
            frames = 0; draw_time = 0; report_at = now + 10;
        }
    }
    return 0;
}
