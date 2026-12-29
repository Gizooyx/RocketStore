/* RocketStore for PS4 - platform layer. GPL-3.0-or-later.
 * The BGFT install sequence follows LightningMods/PS4-Store (GPL-3.0), Store/src/platform_ps4.c.
 * The sandbox escape uses the GoldHEN SDK call (syscall 500, MIT, GoldHEN_Plugins_SDK). */
#include "common.h"
#include <stdio.h>
#include <string.h>

static char user_name[40]; /* the profile's name for the welcome on the start screen */
const char* plat_user_name(void) { return user_name; }
static int32_t profile_user;

/* the name shown on the dashboard: firstName/lastName in the profile cache's online.json,
 * else the local user name. Readable only after the jailbreak. */
static void read_profile_name(void) {
    char path[96], *b;
    snprintf(path, sizeof path, "/system_data/priv/cache/profile/0x%08X/online.json", (unsigned)profile_user);
    size_t n = plat_read_file(path, (uint8_t**)&b);
    if (!n) return;
    char first[40] = "", last[40] = "";
    const char* keys[2] = {"\"firstName\"", "\"lastName\""};
    char* out[2] = {first, last};
    for (int k = 0; k < 2; k++) {
        char* p = strstr(b, keys[k]);
        if (!p || !(p = strchr(p + strlen(keys[k]), '"'))) continue;
        p++;
        size_t i = 0;
        while (*p && *p != '"' && i < 39) out[k][i++] = *p++;
        out[k][i] = 0;
    }
    free(b);
    if (first[0]) snprintf(user_name, sizeof user_name, last[0] ? "%s %s" : "%s", first, last);
}

#include <dirent.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <orbis/AppInstUtil.h>
#include <orbis/Sysmodule.h>
#include <orbis/SystemService.h>
#include <orbis/CommonDialog.h>
#include <orbis/ImeDialog.h>
#include <orbis/UserService.h>
#include <orbis/libkernel.h>

/* ---------------------------------------------------------------- GoldHEN SDK: jailbreak */
struct jailbreak_backup {
    uint32_t cr_uid, cr_ruid, cr_rgid, cr_groups;
    uint64_t cr_paid;
    uint64_t cr_caps[2];
    void* cr_prison;
    void *fd_cdir, *fd_jdir, *fd_rdir;
};
int orbis_syscall(int num, ...);
__asm__(".intel_syntax noprefix\n"
        ".global orbis_syscall\n"
        "orbis_syscall:\n"
        "  mov rax, 0\n"
        "  mov r10, rcx\n"
        "  syscall\n"
        "  jb 1f\n"
        "  ret\n"
        "1:\n"
        "  mov rax, -1\n"
        "  ret\n"
        ".att_syntax prefix\n");
#define GOLDHEN_SDK_CMD_VERSION   0
#define GOLDHEN_SDK_CMD_JAILBREAK 2

/* ---------------------------------------------------------------- BGFT (private API, as in PS4-Store) */
enum { BGFT_TASK_OPTION_INVISIBLE = 0x2 };
struct bgft_download_param {
    int user_id;
    int entitlement_type;
    const char* id;
    const char* content_url;
    const char* content_ex_url;
    const char* content_name;
    const char* icon_path;
    const char* sku_id;
    int option;
    const char* playgo_scenario_id;
    const char* release_date;
    const char* package_type;
    const char* package_sub_type;
    unsigned long package_size;
};
struct bgft_download_param_ex { struct bgft_download_param param; unsigned int slot; };
struct bgft_task_progress {
    unsigned int bits;
    int error_result;
    unsigned long length, transferred, length_total, transferred_total;
    unsigned int num_index, num_total, rest_sec, rest_sec_total;
    int preparing_percent, local_copy_percent;
};
struct bgft_init_params { void* heap; size_t heap_size; };
int sceBgftServiceInit(struct bgft_init_params* params);
int sceBgftServiceIntDownloadRegisterTaskByStorageEx(struct bgft_download_param_ex* params, int* task_id);
int sceBgftServiceDownloadStartTask(int task_id);
int sceBgftServiceDownloadGetProgress(int task_id, struct bgft_task_progress* progress);
int sceBgftServiceIntDownloadUnregisterTask(int task_id);
int sceBgftServiceDownloadFindTaskByContentId(const char* content_id, int sub_type, int* task_id);

#define SYSMODULE_INTERNAL_SYSTEM_SERVICE 0x80000010
#define SYSMODULE_INTERNAL_USER_SERVICE   0x80000011
#define SYSMODULE_INTERNAL_NETCTL         0x80000009
#define SYSMODULE_INTERNAL_NET            0x8000001C
#define SYSMODULE_INTERNAL_HTTP           0x8000000A
#define SYSMODULE_INTERNAL_SSL            0x8000000B
#define SYSMODULE_INTERNAL_BGFT           0x8000002A
#define SYSMODULE_INTERNAL_APPINSTUTIL    0x80000014

static FILE* logf_;
static pthread_mutex_t log_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t inst_mu = PTHREAD_MUTEX_INITIALIZER;
static int user_id = -1;
static uint64_t t0;
static char source[200] = OS_CATALOG_URL;
static bool appinst_ready, bgft_ready;

void plat_log(const char* fmt, ...) {
    char line[1024];
    va_list ap;
    va_start(ap, fmt);
    int n = snprintf(line, sizeof line, "[%7.2f] ", plat_now());
    vsnprintf(line + n, sizeof line - n, fmt, ap);
    va_end(ap);
    pthread_mutex_lock(&log_mu);
    if (logf_) { fputs(line, logf_); fputc('\n', logf_); fflush(logf_); }
    pthread_mutex_unlock(&log_mu);
    printf("%s\n", line);
}

/* Not clock_gettime(CLOCK_MONOTONIC): in this libc that constant is CPU time on the PS4 kernel
   (noted in PS4-Store's platform layer). The process time is wall clock since start. */
double plat_now(void) { return (double)(sceKernelGetProcessTime() - t0) * 1e-6; }
int plat_user_id(void) { return user_id; }
const char* plat_source(void) { return source; }
bool plat_source_is_dev(void) { return strncmp(source, "http://", 7) == 0; }

size_t plat_read_file(const char* path, uint8_t** out) {
    *out = NULL;
    FILE* f = fopen(path, "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n <= 0) { fclose(f); return 0; }
    uint8_t* b = malloc((size_t)n + 1);
    size_t r = b ? fread(b, 1, (size_t)n, f) : 0;
    fclose(f);
    if (r != (size_t)n) { free(b); return 0; }
    b[n] = 0;
    *out = b;
    return r;
}

static bool bgft_module_ok, appinst_module_ok;

bool plat_init(void) {
    t0 = sceKernelGetProcessTime();
    /* jailbreak first: the installer module (AppInstUtil) only loads for a jailbroken process, as in PS4-Store */
    struct jailbreak_backup jb;
    memset(&jb, 0, sizeof jb);
    int ver = orbis_syscall(500, GOLDHEN_SDK_CMD_VERSION, NULL);
    int jr = orbis_syscall(500, GOLDHEN_SDK_CMD_JAILBREAK, &jb);

    static const uint32_t mods[] = {SYSMODULE_INTERNAL_SYSTEM_SERVICE, SYSMODULE_INTERNAL_USER_SERVICE, 0x80000024 /* pad */,
                                    SYSMODULE_INTERNAL_NETCTL, SYSMODULE_INTERNAL_NET, SYSMODULE_INTERNAL_HTTP,
                                    SYSMODULE_INTERNAL_SSL, 0x80000018 /* common dialog */, 0x80000026 /* sysutil */,
                                    SYSMODULE_INTERNAL_BGFT, SYSMODULE_INTERNAL_APPINSTUTIL};
    int mod_ret[16];
    for (size_t i = 0; i < sizeof mods / sizeof mods[0]; i++) mod_ret[i] = sceSysmoduleLoadModuleInternal(mods[i]);

    mkdir(OS_DATA_DIR, 0777);
    mkdir(OS_TMP_DIR, 0777);
    rename(OS_DATA_DIR "/log.txt", OS_DATA_DIR "/log.prev.txt"); /* keep the run before, e.g. the one an update closed */
    logf_ = fopen(OS_DATA_DIR "/log.txt", "w");
    uint8_t* s; size_t n = plat_read_file(OS_DATA_DIR "/source.txt", &s); /* for testing against the dev server */
    if (n) {
        while (n && (s[n - 1] <= ' ' || s[n - 1] == '/')) n--;
        if (n > 7 && n < sizeof source) { memcpy(source, s, n); source[n] = 0; }
        free(s);
    }
    plat_log("catalog source: %s", source);
    plat_log("RocketStore %s, GoldHEN SDK version 0x%x, jailbreak %d, uid %d", OS_VERSION, ver, jr, (int)getuid());
    for (size_t i = 0; i < sizeof mods / sizeof mods[0]; i++) {
        plat_log("module 0x%08X: 0x%08X", mods[i], (unsigned)mod_ret[i]);
        if (mods[i] == SYSMODULE_INTERNAL_BGFT) bgft_module_ok = mod_ret[i] == 0;
        if (mods[i] == SYSMODULE_INTERNAL_APPINSTUTIL) appinst_module_ok = mod_ret[i] == 0;
    }
    /* RocketStore packages in /data/pkg that are installed already (this version or older): a newer one waits to be installed and stays */
    DIR* pd = opendir("/data/pkg");
    if (pd) {
        struct dirent* e;
        while ((e = readdir(pd))) {
            int v[3] = {0}, cur[3] = {0};
            const char* n = e->d_name;
            size_t len = strlen(n);
            if (strncmp(n, "RocketStore-", 12) || len < 16 || strcmp(n + len - 4, ".pkg")) continue;
            if (sscanf(n + 12 + (n[12] == 'v'), "%d.%d.%d", &v[0], &v[1], &v[2]) != 3) continue;
            sscanf(OS_VERSION, "%d.%d.%d", &cur[0], &cur[1], &cur[2]);
            long a = v[0] * 1000000L + v[1] * 1000 + v[2], b = cur[0] * 1000000L + cur[1] * 1000 + cur[2];
            if (a > b) continue;
            char p[300];
            snprintf(p, sizeof p, "/data/pkg/%s", n);
            if (unlink(p) == 0) plat_log("removed installed package %s", p);
        }
        closedir(pd);
    }
    /* leftovers from an interrupted install */
    DIR* td = opendir(OS_TMP_DIR);
    if (td) {
        struct dirent* e;
        while ((e = readdir(td))) {
            if (e->d_name[0] == '.') continue;
            char p[256];
            snprintf(p, sizeof p, OS_TMP_DIR "/%s", e->d_name);
            if (unlink(p) == 0) plat_log("removed leftover %s", p);
        }
        closedir(td);
    }

    sceUserServiceInitialize(NULL);
    sceUserServiceGetInitialUser(&user_id);
    if (sceUserServiceGetUserName(user_id, user_name, sizeof user_name) != 0) user_name[0] = 0;
    profile_user = user_id;
    read_profile_name();
    plat_log("profile name: %s", user_name[0] ? "found" : "none");
    sceSystemServiceHideSplashScreen();
    return jr == 0;
}

/* ---------------------------------------------------------------- installed apps */
static void sfo_get(const uint8_t* s, size_t n, const char* key, char* out, size_t out_n) {
    out[0] = 0;
    if (n < 20 || memcmp(s, "\0PSF", 4) != 0) return;
    uint32_t kt = *(const uint32_t*)(s + 8), dt = *(const uint32_t*)(s + 12), cnt = *(const uint32_t*)(s + 16);
    for (uint32_t i = 0; i < cnt && 20 + i * 16 + 16 <= n; i++) {
        const uint8_t* e = s + 20 + i * 16;
        uint16_t ko = *(const uint16_t*)e, fmt = *(const uint16_t*)(e + 2);
        uint32_t len = *(const uint32_t*)(e + 4), dof = *(const uint32_t*)(e + 12);
        if (kt + ko >= n || strcmp((const char*)s + kt + ko, key) != 0) continue;
        if (fmt == 0x404 || dt + dof + len > n) return;
        size_t m = len < out_n - 1 ? len : out_n - 1;
        memcpy(out, s + dt + dof, m);
        out[m] = 0;
        return;
    }
}

int plat_scan_installed(Installed* out, int max) {
    DIR* d = opendir("/user/app");
    if (!d) { plat_log("cannot open /user/app"); return 0; }
    int n = 0;
    struct dirent* e;
    while ((e = readdir(d)) && n < max) {
        if (strlen(e->d_name) != 9) continue;
        char p[256];
        snprintf(p, sizeof p, "/system_data/priv/appmeta/%s/param.sfo", e->d_name);
        uint8_t* s;
        size_t len = plat_read_file(p, &s);
        if (!len) continue;
        Installed* a = &out[n];
        memset(a, 0, sizeof *a);
        snprintf(a->title_id, sizeof a->title_id, "%s", e->d_name);
        sfo_get(s, len, "TITLE", a->title, sizeof a->title);
        sfo_get(s, len, "APP_VER", a->app_ver, sizeof a->app_ver);
        if (!a->app_ver[0]) sfo_get(s, len, "VERSION", a->app_ver, sizeof a->app_ver);
        free(s);
        snprintf(p, sizeof p, "/user/app/%s/app.pkg", e->d_name);
        struct stat st;
        if (stat(p, &st) == 0) a->pkg_size = (uint64_t)st.st_size;
        n++;
    }
    closedir(d);
    /* themes: /user/addcont/I0000000x/<content id>/ac.pkg, the title id is part of the content id */
    DIR* ad = opendir("/user/addcont");
    while (ad && (e = readdir(ad))) {
        if (e->d_name[0] != 'I') continue;
        char p[256];
        snprintf(p, sizeof p, "/user/addcont/%s", e->d_name);
        DIR* td = opendir(p);
        struct dirent* c;
        while (td && (c = readdir(td)) && n < max) {
            if (strlen(c->d_name) < 17 || c->d_name[6] != '-' || c->d_name[16] != '_') continue;
            char id[10];
            memcpy(id, c->d_name + 7, 9); id[9] = 0;
            bool dup = false;
            for (int k = 0; k < n; k++) if (!strcmp(out[k].title_id, id)) dup = true;
            if (dup) continue;
            Installed* a = &out[n++];
            memset(a, 0, sizeof *a);
            snprintf(a->title_id, sizeof a->title_id, "%s", id);
            a->addon = true;
        }
        if (td) closedir(td);
    }
    if (ad) closedir(ad);
    plat_log("installed apps: %d", n);
    return n;
}

/* ---------------------------------------------------------------- install */
static bool installer_init(void) {
    if (!bgft_module_ok || !appinst_module_ok) { plat_log("installer modules not loaded (bgft %d, appinst %d)", bgft_module_ok, appinst_module_ok); return false; }
    plat_log("install: AppInstUtil init");
    if (!appinst_ready) appinst_ready = sceAppInstUtilInitialize() == 0;
    plat_log("install: AppInstUtil %d, BGFT init", appinst_ready);
    if (!bgft_ready) {
        static struct bgft_init_params params;
        params.heap_size = 1024 * 1024;
        params.heap = calloc(1, params.heap_size);
        bgft_ready = params.heap && sceBgftServiceInit(&params) == 0;
    }
    plat_log("install: BGFT %d", bgft_ready);
    return appinst_ready && bgft_ready;
}

/* Removes an installed app, like deleting it on the home screen. */
int plat_uninstall(const char* title_id) {
    if (!installer_init()) return -1;
    int r = sceAppInstUtilAppUnInstall(title_id);
    plat_log("uninstall %s: 0x%08X", title_id, (unsigned)r);
    return r;
}

/* Installs a local PKG through the system's background installer, then deletes the file. */
int plat_install_pkg(const char* pkg, const char* name, progress_fn cb, void* user) {
    char title_id[16] = {0};
    int is_app = 0, task = -1, ret;
    pthread_mutex_lock(&inst_mu);
    if (!installer_init()) { pthread_mutex_unlock(&inst_mu); unlink(pkg); return -1; }
    plat_log("install: reading title id");
    ret = sceAppInstUtilGetTitleIdFromPkg(pkg, title_id, &is_app);
    plat_log("install: title id %s (0x%08X), registering task", title_id, (unsigned)ret);
    if (ret) goto fail;
    /* BGFT runs in the system shell, where /data is not mapped: give it the real path /user/data/... */
    char real[256];
    if (strncmp(pkg, "/data/", 6) == 0) snprintf(real, sizeof real, "/user%s", pkg);
    else snprintf(real, sizeof real, "%s", pkg);
    struct stat rs;
    memset(&rs, 0, sizeof rs);
    plat_log("install: package path for the installer %s (%s)", real, stat(real, &rs) == 0 ? "exists" : "MISSING");
    char cid[40] = {0};
    FILE* cf = fopen(pkg, "rb");
    if (cf) { fseek(cf, 0x40, SEEK_SET); fread(cid, 1, 36, cf); fclose(cf); }
    struct bgft_download_param_ex dp;
    memset(&dp, 0, sizeof dp);
    /* user, content ID, package type and size let the installer treat a newer version as an update
     * of the installed app (as OpenWorld and Swoop do) instead of refusing it as installed already */
    dp.param.user_id = user_id;
    dp.param.entitlement_type = 5;
    dp.param.id = cid;
    dp.param.package_type = is_app ? "PS4GD" : "PS4AC"; /* app, or additional content such as a theme */
    dp.param.package_sub_type = "";
    /* stat() reports wrong sizes here (its struct layout differs on the PS4), so the size is measured with fseeko */
    unsigned long pkg_size = 0;
    FILE* sf = fopen(pkg, "rb");
    if (sf) { if (fseeko(sf, 0, SEEK_END) == 0) pkg_size = (unsigned long)ftello(sf); fclose(sf); }
    dp.param.package_size = pkg_size;
    dp.param.content_url = real;
    dp.param.content_name = name;
    dp.param.icon_path = "/update/fakepic.png";
    dp.param.playgo_scenario_id = "0";
    dp.param.option = BGFT_TASK_OPTION_INVISIBLE;
    plat_log("install: registering %s (user %d, type %s, %lu bytes)", cid, user_id, dp.param.package_type, dp.param.package_size);
    ret = sceBgftServiceIntDownloadRegisterTaskByStorageEx(&dp, &task);
    plat_log("install: register 0x%08X, task %d", (unsigned)ret, task);
    if (ret == (int)0x80990086) {
        /* a task for this package is still in the system's download list (an earlier failed try): remove it */
        int removed = 0;
        for (int sub = 0; sub < 16; sub++) {
            int old = -1;
            if (sceBgftServiceDownloadFindTaskByContentId(cid, sub, &old) == 0 && old >= 0) {
                int u = sceBgftServiceIntDownloadUnregisterTask(old);
                plat_log("install: removed old task %d for %s (type %d): 0x%08X", old, cid, sub, (unsigned)u);
                removed++;
            }
        }
        plat_log("install: task already registered (0x80990086), removed %d, trying again", removed);
        job_say(SAY_WARN, "an old download entry is in the way: removed it, trying again");
        ret = sceBgftServiceIntDownloadRegisterTaskByStorageEx(&dp, &task);
    }
    if ((ret == (int)0x80990088 || ret == (int)0x80990015) && strcmp(title_id, OS_TITLE_ID) == 0) {
        /* never remove RocketStore itself: it could not install the new version afterwards */
        plat_log("install %s: this version is installed already (0x%08X)", title_id, (unsigned)ret);
        job_say(SAY_ERR, "this version of RocketStore is installed already");
        goto fail;
    }
    if (ret == (int)0x80990088 || ret == (int)0x80990015) {
        /* last resort for other apps, as PS4-Store does: remove the app and register again */
        plat_log("install %s: reinstall (0x%08X)", title_id, (unsigned)ret);
        job_say(SAY_WARN, "this version is installed already: reinstalling");
        if ((ret = sceAppInstUtilAppUnInstall(title_id)) != 0) goto fail;
        ret = sceBgftServiceIntDownloadRegisterTaskByStorageEx(&dp, &task);
    }
    plat_log("install: task %d (0x%08X), starting", task, (unsigned)ret);
    if (ret) goto fail;
    if ((ret = sceBgftServiceDownloadStartTask(task)) != 0) goto fail;
    plat_log("install: started");
    pthread_mutex_unlock(&inst_mu);
    unsigned long last_moved = 0;
    double moved_at = plat_now();
    for (;;) {
        struct bgft_task_progress pr;
        memset(&pr, 0, sizeof pr);
        ret = sceBgftServiceDownloadGetProgress(task, &pr);
        if (ret) break;
        if (pr.error_result) { ret = pr.error_result; plat_log("install: progress error 0x%08X after %lu of %lu", (unsigned)ret, pr.transferred, pr.length);
                               job_say(SAY_ERR, "installer error 0x%08X", (unsigned)ret); break; }
        if (cb && pr.length) cb(user, pr.transferred, pr.length);
        if (pr.length && pr.transferred >= pr.length) break;
        if (job_cancel) { plat_log("install: cancelled at %lu of %lu", pr.transferred, pr.length); ret = OS_CANCELLED; break; }
        if (pr.transferred != last_moved) { last_moved = pr.transferred; moved_at = plat_now(); }
        else if (plat_now() - moved_at > 90) {
            plat_log("install: no progress for 90 s at %lu of %lu", pr.transferred, pr.length);
            job_say(SAY_ERR, "the installer made no progress");
            ret = -1;
            break;
        }
        sceKernelUsleep(100000);
    }
    if (ret == 0 && is_app) {
        /* the installer has taken the package, but the system is still writing the app: removing the package or the
         * task now cancels the install of large apps. Wait until the installed copy is complete (up to 20 minutes). */
        char dst[96];
        snprintf(dst, sizeof dst, "/user/app/%s/app.pkg", title_id);
        job_say(SAY_INFO, "finishing the install …");
        unsigned long have = 0;
        int waited = 0;
        for (; waited < 12000; waited++) {
            FILE* f = fopen(dst, "rb");
            have = 0;
            if (f) { if (fseeko(f, 0, SEEK_END) == 0) have = (unsigned long)ftello(f); fclose(f); }
            if (have >= pkg_size) break;
            if (job_cancel) break;
            if (cb && pkg_size) cb(user, have, pkg_size);
            sceKernelUsleep(100000);
        }
        plat_log("install %s: installed copy %lu of %lu bytes after %.1f s", title_id, have, pkg_size, waited / 10.0);
        if (have < pkg_size) { job_say(SAY_ERR, "the system did not finish the install"); ret = -1; }
        else sceKernelUsleep(2000000); /* let the system write the app's info */
    }
    unlink(pkg);
    int u = sceBgftServiceIntDownloadUnregisterTask(task);
    plat_log("install %s done: 0x%08X (task %d removed: 0x%08X)", title_id, (unsigned)ret, task, (unsigned)u);
    return ret;
fail:
    pthread_mutex_unlock(&inst_mu);
    plat_log("install %s failed: 0x%08X", pkg, (unsigned)ret);
    unlink(pkg);
    return ret ? ret : -1;
}

void plat_relaunch(void) {
    sceSystemServiceLoadExec("/app0/eboot.bin", NULL);
}


/* ---------------------------------------------------------------- system keyboard
 * Loaded the way NULL store does it (libSceIme and libSceImeDialog through sceSysmoduleLoadModule,
 * then the common dialog setup). Loaded by file path instead, the keyboard confirmed with circle. */
static bool ime_ready, ime_open;
static uint16_t ime_buf[130], ime_title[64];
static int ime_none_frames;

static void to_utf16(const char* s, uint16_t* out, size_t cap) {
    size_t n = 0;
    while (*s && n + 1 < cap) {
        unsigned c = (unsigned char)*s++;
        if (c >= 0xC0 && (*s & 0xC0) == 0x80) {
            if (c < 0xE0) { c = ((c & 31) << 6) | (*s++ & 63); }
            else if ((s[1] & 0xC0) == 0x80) { c = ((c & 15) << 12) | ((s[0] & 63) << 6) | (s[1] & 63); s += 2; }
        }
        out[n++] = (uint16_t)(c < 0x80 || c >= 0xA0 ? c : '?');
    }
    out[n] = 0;
}

bool plat_text_begin(const char* title, const char* initial) {
    if (ime_open || user_id < 0) return false;
    if (!ime_ready) {
        int a = sceSysmoduleLoadModule(ORBIS_SYSMODULE_LIBIME);
        int b = sceSysmoduleLoadModule(ORBIS_SYSMODULE_IME_DIALOG);
        int c = sceCommonDialogInitialize();
        plat_log("keyboard: ime 0x%08X, ime dialog 0x%08X, common dialog 0x%08X", (unsigned)a, (unsigned)b, (unsigned)c);
        if (a || b) return false;
        ime_ready = true;
    }
    to_utf16(initial, ime_buf, 129);
    to_utf16(title, ime_title, 64);
    OrbisImeDialogSetting p;
    memset(&p, 0, sizeof p);
    p.userId = (uint32_t)user_id;
    p.type = ORBIS_TYPE_DEFAULT;
    p.enterLabel = ORBIS_BUTTON_LABEL_SEARCH;
    p.maxTextLength = 128;
    p.inputTextBuffer = (wchar_t*)ime_buf;
    p.title = (const wchar_t*)ime_title;
    int r = sceImeDialogInit(&p, NULL);
    plat_log("keyboard open: 0x%08X", (unsigned)r);
    if (r) return false;
    ime_open = true; ime_none_frames = 0;
    return true;
}

int plat_text_poll(char* out, size_t cap) {
    if (!ime_open) return -1;
    OrbisDialogStatus st = sceImeDialogGetStatus();
    if (st == ORBIS_DIALOG_STATUS_RUNNING) { ime_none_frames = 0; return 0; }
    if (st == ORBIS_DIALOG_STATUS_NONE && ++ime_none_frames <= 120) return 0;
    OrbisDialogResult res;
    memset(&res, 0, sizeof res);
    int r = st == ORBIS_DIALOG_STATUS_STOPPED ? sceImeDialogGetResult(&res) : -1;
    sceImeDialogTerm();
    ime_open = false;
    plat_log("keyboard closed: status %d, result 0x%08X, end %d", (int)st, (unsigned)r, (int)res.endstatus);
    if (r || res.endstatus != ORBIS_DIALOG_OK) return -1;
    size_t n = 0;
    for (int i = 0; ime_buf[i] && n + 4 < cap; i++) {
        unsigned c = ime_buf[i];
        if (c < 0x80) out[n++] = (char)c;
        else if (c < 0x800) { out[n++] = (char)(0xC0 | c >> 6); out[n++] = (char)(0x80 | (c & 63)); }
        else { out[n++] = (char)(0xE0 | c >> 12); out[n++] = (char)(0x80 | ((c >> 6) & 63)); out[n++] = (char)(0x80 | (c & 63)); }
    }
    out[n] = 0;
    return 1;
}
