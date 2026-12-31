/* SPDX-License-Identifier: AGPL-3.0-or-later
 * AU Comms: free04's end of the link on the goggles, and the way in for other mods there (serve.h). dji_glasses owns the bus host the O4 can reach (glass:0,
 * 0x1c00), so we watch for that client being started and add one command to it. The O4 asks, our
 * datagrams travel in the answer (f4/f4peer.h). DJI's own commands are never replaced: the framework
 * refuses a number that is taken. */
#include "tg.h"
#include "tg_status.h"
#include "tg_popup.h"
#include "hud.h"
#include "f4/f4peer.h"
#include "f4/f4probe.h"
#include "serve.h"
#include "list.h"
#include <dlfcn.h>
#include <pthread.h>
#include <sched.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <time.h>

TG_MOD("ramiss_au_comms");
#define HOST_GLASS 0x1c00
#define HOST_LINK 0x1204      /* f4linkd on the air unit */
#define BACK_BPS 8000      /* from the goggles to the O4, all mods together */
#define EXPORT __attribute__((visibility("default")))

typedef struct __attribute__((packed)) { uint32_t msg_id; uint16_t machine, host, attrib, pad0, seq, pad1; uint32_t len; uint8_t data[]; } duss_msg;
typedef struct { int (*req)(void *client, duss_msg *m, void *user); void *ack; uint32_t flags, pad; void *user, *reserved; } duss_cmd;

static const tg_host *H; static const int set = 126, cmd = 4;      /* must match state/link.conf on the air unit */ static f4peer *P; static void *glass;
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER; static char file[128]; static int rec, dirty = 1; static int64_t last;
static char reading[300]; static int fresh, asked, rtt = -1, lost, rmin, rmax = -1, bout = -1, bin = -1, cap = -1, lim, mode, share, need, linked, testing, setup = 1; static char by[25], limits[64], heard[4][200]; static int nheard; static char theirs[64 * 50]; static int64_t theirs_at;      /* what came in; under mu */

static int64_t ms(void) { struct timespec t; clock_gettime(CLOCK_BOOTTIME, &t); return t.tv_sec * 1000LL + t.tv_nsec / 1000000; }
static int64_t us64(void) { struct timespec t; clock_gettime(CLOCK_BOOTTIME, &t); return t.tv_sec * 1000000LL + t.tv_nsec / 1000; }
static uint32_t us(void) { struct timespec t; clock_gettime(CLOCK_BOOTTIME, &t); return (uint32_t)(t.tv_sec * 1000000ULL + t.tv_nsec / 1000); }
static int cfg(const char *k, int dflt) { char v[16] = ""; return H->cfg_get(NULL, k, v, sizeof v) > 0 ? atoi(v) : dflt; }

static uint32_t to_mod(const char *mod, const char *t, int64_t now) { uint8_t b[F4M_PRE + 100]; uint32_t h = f4link_hash(mod); int n = (int)strlen(t); memcpy(b, &h, 4); b[4] = 0; memcpy(b + F4M_PRE, t, (size_t)n); return f4peer_send(P, F4CH_MOD, b, F4M_PRE + n, now); }

/* on the bus thread of dji_glasses: memory only, no files, no waiting */
static void deliver(void *u, int ch, const uint8_t *m, int n) {
    (void)u; uint32_t mod = 0; int topic = -1;
    if (ch == F4CH_ECHO) { sv_deliver(f4link_hash("echo"), 0, m, n); f4peer_send(P, ch, m, n, ms()); return; }
    if (ch == F4CH_MOD) { if (n < F4M_PRE) return; memcpy(&mod, m, 4); topic = m[4]; m += F4M_PRE; n -= F4M_PRE; sv_deliver(mod, topic, m, n); }
    if (mod == f4link_hash("au_stats") && !topic && n > 0 && n < (int)sizeof reading) { pthread_mutex_lock(&mu); memcpy(reading, m, n); reading[n] = 0; fresh++; pthread_mutex_unlock(&mu); return; }
    if (ch == F4CH_LINK && n > 0 && n < 220) { char t[220]; int v[2], r, l, a = 0, b = -1, o = -1, i = -1; memcpy(t, m, n); t[n] = 0; if (sscanf(t, "rtt=%d,lost=%d,min=%d,max=%d,out=%d,in=%d", &r, &l, &a, &b, &o, &i) >= 2) { pthread_mutex_lock(&mu); rtt = r; lost = l; rmin = a; rmax = b; bout = o; bin = i; cap = hud_pair(t, "cap", v) > 0 ? v[0] : -1; lim = hud_pair(t, "lim", v) > 0 ? v[0] : 0; int was = mode; mode = hud_pair(t, "mode", v) > 0 ? v[0] : 0; linked = 1; share = hud_pair(t, "share", v) > 0 ? v[0] : 0; need = hud_pair(t, "need", v) > 0 ? v[0] : 0; { char *q = strstr(t, ",by="); snprintf(by, sizeof by, "%.24s", q ? q + 4 : ""); } dirty |= was != mode || need != asked; asked = need; b = was != mode; r = mode; pthread_mutex_unlock(&mu); if (b) f4peer_limit(P, 0, 0, r >= 2); } return; }
    if (ch == F4CH_MODS && n < (int)sizeof theirs) { pthread_mutex_lock(&mu); memcpy(theirs, m, (size_t)n); theirs[n] = 0; theirs_at = ms(); pthread_mutex_unlock(&mu); return; }
    if (ch == F4CH_SPEED && n > 0 && n < 200) {
        char t[200], s[64]; memcpy(t, m, n); t[n] = 0; int r = hud_speed(s, sizeof s, t);
        pthread_mutex_lock(&mu); if (r >= 0) { testing = r; memcpy(limits, s, sizeof s); } if (nheard < 4) memcpy(heard[nheard++], t, sizeof t); pthread_mutex_unlock(&mu); return;
    }
    if (mod != f4link_hash("recname") || topic || n < 1 || n > 250) return;
    char j[256], f[128] = ""; int r = 0; memcpy(j, m, n); j[n] = 0;
    if (sscanf(j, "{\"rec\":%d,\"file\":\"%127[A-Za-z0-9._/-]\"}", &r, f) < 1) return;
    pthread_mutex_lock(&mu); if (r != rec || strcmp(f, file)) { rec = r; snprintf(file, sizeof file, "%s", f); dirty = 1; } pthread_mutex_unlock(&mu);
}
/* the O4's chip clock, kept by DJI's radio: "Source time" (the O4's) and "Local time" (ours) once a second. Read on the status thread */
static int64_t radio_ahead, radio_at;      /* the O4's clock minus our chip clock; when read, ms */
static int up_to(const void *a, const void *b) { int64_t x = *(const int64_t *)a, y = *(const int64_t *)b; return (x > y) - (x < y); }
static void radio_clock(void) {
    const char *t = getenv("F4_TIMESYNC"); FILE *f = fopen(t ? t : "/proc/driver/timesync", "re"); char l[200]; int64_t d[32], at[32], now = f4_chip_us(); int n = 0, k = 0; if (!f) return;
    while (fgets(l, sizeof l, f)) { int no; long long ix, src, inf, loc, dif; if (n < 32 && sscanf(l, "%d %lld %lld %lld %lld %lld", &no, &ix, &src, &inf, &loc, &dif) == 6 && src - loc == dif) { d[n] = dif; at[n++] = loc; } }
    fclose(f); if (!n || now - at[n - 1] > 2500000 || now < at[n - 1] - 1000000) return;      /* silent for long: another O4, or it restarted */
    int64_t v = d[n - 1]; for (int i = 0; i < n; i++) if (now - at[i] < 8000000 && llabs(d[i] - v) < 1000) d[k++] = d[i];
    qsort(d, (size_t)k, sizeof *d, up_to); __atomic_store_n(&radio_ahead, d[k / 2], __ATOMIC_RELAXED); __atomic_store_n(&radio_at, ms(), __ATOMIC_RELEASE);
}
/* DJI's own view on the goggles. Connected: byte 200 of a shared file that also exists on the O4 (mods/link/src/video.h); its field
 * for the mode stays 0 here. Race Mode: what DJI's menu shows, asked again by DJI at each connection and each change; the function only
 * reads it (libapp_util.so, in this very process). level: 1 normal, 2 Race Mode, -1 = cannot tell */
static void radio_state(int *conn, int *level) {
    static int fd = -1; static int64_t again; uint8_t b[2][1]; const char *t = getenv("F4_GWLM"); *conn = *level = -1;
    if (fd < 0 && ms() >= again) { again = ms() + 2000; fd = open(t ? t : "/dev/wlm_shm_XXXXXXXXX", O_RDONLY | O_CLOEXEC | O_NOFOLLOW); }
    if (fd < 0 || pread(fd, b[0], 1, 200) != 1 || pread(fd, b[1], 1, 482) != 1 || b[0][0] > 1) return;
    *conn = b[0][0]; if (t) { *level = b[1][0] & 7; return; }      /* tests */
    static int (*racing)(void); static int looked; if (!looked) { looked = 1; void *l = dlsym(RTLD_DEFAULT, "eventTrackGetRacingMode"); if (!l) { void *d = dlopen("libapp_util.so", RTLD_NOW | RTLD_NOLOAD); if (d) l = dlsym(d, "eventTrackGetRacingMode"); } racing = (int (*)(void))l; }
    if (racing) *level = (racing() & 0xff) ? 2 : 1;
}
static int race_allowed;
/* why there are no messages, for the mods and the user (f4link_state in f4/f4link.h) */
static const char *why(int up, int md) {
    int conn, level; static pthread_mutex_t m = PTHREAD_MUTEX_INITIALIZER; pthread_mutex_lock(&m); radio_state(&conn, &level); pthread_mutex_unlock(&m);
    int64_t c = __atomic_load_n(&radio_at, __ATOMIC_ACQUIRE); if (c && ms() - c < 3500) conn = 1;      /* its clock arrives, also in Race Mode */
    if (level == 2 && conn > 0) { if (!__atomic_load_n(&race_allowed, __ATOMIC_RELAXED)) return "race"; if (!up) return "wait"; }
    return up ? md == 3 ? "user" : "ok" : conn == 1 ? "silent" : "none";
}
#define GYRO "au_gyro"
static int gyro_on = 1, gyro_always;      /* the user's switches "Expose Camera Gyro" and "Keep Camera Gyro running" */
/* live data and the question for our clock. The answer's length, 0 for none; out holds F4V_ANSWER */
static int live_in(const uint8_t *d, int n, uint8_t *out) {
    int64_t t = us64(); if (d[3] == F4V_CLOCK) { memcpy(out, d, F4V_ASK); int64_t x = __atomic_load_n(&radio_at, __ATOMIC_ACQUIRE); x = x && ms() - x < 3000 ? f4_chip_us() + __atomic_load_n(&radio_ahead, __ATOMIC_RELAXED) : 0; memcpy(out + F4V_ASK, &t, 8); memcpy(out + 16, &x, 8); return F4V_ANSWER; }
    uint32_t mod; if (d[3] != F4V_DATA || n < F4V_HDR) return 0;
    memcpy(&mod, d + 8, 4); if (mod != sv_watch || __atomic_load_n(&gyro_on, __ATOMIC_RELAXED)) sv_live(d, n, t);
    return 0;
}
/* DJI's thread for messages (event_task) stands still whenever DJI's menu thread does: 0.13 to 0.43 s, about once a minute, often right after the
 * goggles are put on or taken off. The bus library has a way around it, a thread of its own for commands with the flag 2. That one starts with
 * normal priority, so it takes the lowest real-time one; no limit on its run time here (f4rt.h), that would count for all of dji_glasses. */
static int own_thread;
static void in_time(void) {
    static __thread int done; if (done || !own_thread) return;
    done = 1; struct sched_param p = { .sched_priority = 1 }; if (sched_getscheduler(0) == SCHED_OTHER) sched_setscheduler(0, SCHED_RR | SCHED_RESET_ON_FORK, &p);
}
/* 1 = the same message was here a moment ago. DJI's library hands about 1 in 150 to its own thread and, because it could not count it there at
 * once, also to the usual one. seq is new for every message on the bus, so a question that the O4 repeats is not taken for one */
static int again(uint16_t seq, const uint8_t *d, uint32_t n) {
    static pthread_mutex_t m = PTHREAD_MUTEX_INITIALIZER; static struct { uint64_t h; int64_t at; } was[256]; static unsigned k; uint64_t h = 14695981039346656037ULL ^ seq; int r = 0; int64_t t = ms();
    for (uint32_t i = 0; i < n; i++) h = (h ^ d[i]) * 1099511628211ULL;
    pthread_mutex_lock(&m); for (int i = 0; i < 256 && !r; i++) r = was[i].h == h && t - was[i].at < 2000; if (!r) { was[k % 256].h = h; was[k++ % 256].at = t; } pthread_mutex_unlock(&m); return r;
}
static int on_ask(void *client, duss_msg *m, void *user) {
    static int (*answer)(void *, duss_msg *, const void *, uint32_t); (void)user; uint8_t out[F4B_MAX]; static f4probe probe; static pthread_mutex_t one_probe = PTHREAD_MUTEX_INITIALIZER; in_time();
    if (!answer && !(answer = (int (*)(void *, duss_msg *, const void *, uint32_t))dlsym(RTLD_DEFAULT, "duss_event_resp_data"))) return 0;
    if (!m || m->len > F4P_MAX_DGRAM || (own_thread && again(m->seq, m->data, m->len))) return 0;
    __atomic_store_n(&last, ms(), __ATOMIC_RELAXED);
    int n; if (f4b_is(m->data, (int)m->len) && !f4v_is(m->data, (int)m->len)) { pthread_mutex_lock(&one_probe); n = f4probe_input(&probe, m->data, (int)m->len, us(), out); pthread_mutex_unlock(&one_probe); }
    else n = f4v_is(m->data, (int)m->len) ? live_in(m->data, (int)m->len, out) : f4peer_answer(P, m->data, (int)m->len, out, sizeof out, ms());
    if (n) answer(client, m, out, (uint32_t)n);      /* 0: a counted packet that wants no answer */
    return 0;
}

/* --- finding the client: both functions also run in dji_glasses' children, where H is NULL --- */
EXPORT int duss_event_create_client(void *rt, uint16_t host, void *a1, void *a2, void *x, void **client) {
    static int (*real)(void *, uint16_t, void *, void *, void *, void **);
    if (!real && !(real = (int (*)(void *, uint16_t, void *, void *, void *, void **))dlsym(RTLD_NEXT, "duss_event_create_client"))) return -1;
    int r = real(rt, host, a1, a2, x, client);
    if (!r && H && host == HOST_GLASS && client) __atomic_store_n(&glass, *client, __ATOMIC_RELEASE);
    return r;
}
EXPORT int duss_event_start_client(void *client) {
    static int (*real)(void *);
    if (!real && !(real = (int (*)(void *))dlsym(RTLD_NEXT, "duss_event_start_client"))) return -1;
    int r = real(client);
    if (r || !H || !P || client != __atomic_load_n(&glass, __ATOMIC_ACQUIRE)) return r;
    int (*reg)(void *, int, uint32_t, duss_cmd *) = (int (*)(void *, int, uint32_t, duss_cmd *))dlsym(RTLD_DEFAULT, "duss_event_register_dynamic_command_with_user_data");
    int (*pool)(void *, uint32_t) = (int (*)(void *, uint32_t))dlsym(RTLD_DEFAULT, "duss_event_start_threadpool"); int l = pool ? pool(client, 1) : -1;
    own_thread = !l || l == -1005;      /* -1005: it has one already. Without: DJI's usual thread */
    static duss_cmd d; d.flags = own_thread ? 2 : 0; d.req = on_ask; int e = reg ? reg(client, set, (uint32_t)cmd, &d) : -1;
    TG_LOG(H, e ? TG_WARN : TG_INFO, "command %02x/%02x on 0x%04x: %d; thread of its own: %d", set, cmd, HOST_GLASS, e, l);
    return r;
}

/* The O4 is silent in Race Mode and we only answer, so it could not learn that the user allows messages now. This one goes out unasked */
static int tell_race(void) {
    static int (*send)(void *, duss_msg *); void *c = __atomic_load_n(&glass, __ATOMIC_ACQUIRE); if (!send && !(send = (int (*)(void *, duss_msg *))dlsym(RTLD_DEFAULT, "duss_event_send"))) return -1;
    if (!c) return -1;
    static uint16_t seq; uint8_t b[sizeof(duss_msg) + F4V_RACE_LEN] __attribute__((aligned(8))) = { 0 }; duss_msg *m = (duss_msg *)b; m->msg_id = (uint32_t)set << 16 | (uint16_t)cmd; m->host = HOST_LINK; m->attrib = 0x1000; m->seq = ++seq; m->len = F4V_RACE_LEN; f4v_race(m->data, 1);
    return send(c, m);
}
static int (*race_out)(void) = tell_race;
static void race_turn(int64_t now) {      /* once a second, ten times at most, until it speaks */
    static int64_t at; static int tries; int64_t l = __atomic_load_n(&last, __ATOMIC_RELAXED); if (now - at < 1000) return;
    if (*why(l && now - l < 1500, 0) != 'w') { tries = 0; return; }
    if (tries >= 10) return;
    at = now; tries++; int e = race_out(); TG_LOG(H, TG_INFO, "messages allowed in Race Mode: told the air unit (%d), %d", e, tries);
}

/* --- the live card: core.display's overlay, one mod's at a time (docs/mods.md there). Its pixels are in RAM --- */
#define FRAME TG_PATH_RAM_TMP "/free04-hud"
static struct { char path[256], lockf[256]; int lock; tg_popup_hdr *map; hud_font big, small; int fonts, x, y, w, h, on, mini; uint32_t *px; } O = { .lock = -1 };
#define FRAME_LEN (sizeof(tg_popup_hdr) + (size_t)O.w * O.h * 4)      /* O.w and O.h change only while nothing is shown */

static uint8_t *load(const char *name, size_t *len) {
    char p[300]; int n = H->path(TG_PATH_KIND_FILES, NULL, p, 200); if (n < 0) return NULL;
    snprintf(p + n, sizeof p - n, "/assets/%s", name); int fd = open(p, O_RDONLY | O_CLOEXEC); if (fd < 0) return NULL;
    uint8_t *b = malloc(1 << 18); ssize_t r, k = 0; while (b && k < 1 << 18 && (r = read(fd, b + k, (1 << 18) - k)) > 0) k += r;
    close(fd); *len = (size_t)k; return b;
}
static void hud_init(void) {
    char run[200]; if (H->path(TG_PATH_KIND_RUN, NULL, run, sizeof run) < 0 || !strrchr(run, '/')) return;
    *strrchr(run, '/') = 0; snprintf(O.path, sizeof O.path, "%s/%s", run, TG_FILE_OVERLAY); snprintf(O.lockf, sizeof O.lockf, "%s/%s", run, TG_FILE_OVERLAY_LOCK);
    size_t a = 0, b = 0; uint8_t *f = load("body.bmf", &a), *g = load("label.bmf", &b);
    O.fonts = f && g && !hud_font_load(&O.big, f, a) && !hud_font_load(&O.small, g, b) && (O.px = malloc(HUD_W * HUD_H * 4));
    if (!O.fonts) TG_LOG(H, TG_WARN, "fonts missing: no live card");
}
static void hud_hide(void) {
    if (O.lock < 0) return;
    unlink(O.path); if (O.map) munmap(O.map, FRAME_LEN);
    unlink(FRAME); O.map = NULL; close(O.lock); O.lock = -1;
}
static int hud_open(void) {        /* 0 = the overlay is ours */
    if (O.map) return 0;
    if (O.lock < 0) {
        int l = open(O.lockf, O_RDWR | O_CREAT | O_CLOEXEC, 0644), i = 0; if (l < 0) return -1;
        while (flock(l, LOCK_EX | LOCK_NB)) { if (++i == 10) { close(l); return -1; } usleep(3000); }      /* core.display looks for a moment every 20 ms */
        O.lock = l; unlink(O.path);
    }
    unlink(FRAME); int fd = open(FRAME, O_RDWR | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0644); void *m = MAP_FAILED;
    if (fd >= 0) { if (!posix_fallocate(fd, 0, (off_t)FRAME_LEN)) m = mmap(NULL, FRAME_LEN, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0); close(fd); }
    if (m == MAP_FAILED) { hud_hide(); return -1; }
    O.map = m; *O.map = (tg_popup_hdr){ .magic = TG_POPUP_MAGIC, .x = O.x, .y = O.y, .w = O.w, .h = O.h };
    return 1;
}
static void hud_show(const hud_in *in) {
    static const hud_colors c = { 0xb80b1315, 0xff24474a, 0xffe8f1f1, 0xffa3b5b7, 0xff5fd4c4, 0xffffb020, 0xffe5534b };
    int r = hud_open(); if (r < 0) return;
    if (O.mini) hud_mini(O.px, in, &c, &O.small); else hud_draw(O.px, in, &c, &O.big, &O.small);
    tg_popup_write_card(O.map, O.px, HUD_W, 1);
    if (!r) return;
    char t[280]; snprintf(t, sizeof t, "%s.f4", O.path); unlink(t);       /* first frame complete: now it may be seen */
    if (symlink(FRAME, t) || rename(t, O.path)) { unlink(t); hud_hide(); }
}
static int readings;      /* since the start */
/* what a mod of the O4 asked for, bytes per second, from its last list "room;name:sent:need:state;...". Under mu */
static int their_need(const char *name) { char k[F4M_NAME + 3]; int b, w; snprintf(k, sizeof k, ";%s:", name); const char *p = *name ? strstr(theirs, k) : NULL; return p && sscanf(p + strlen(k), "%d:%d", &b, &w) == 2 ? w : 0; }
static void *hud(void *arg) {
    (void)arg; const struct sched_param sp = { 0 }; pthread_setschedparam(pthread_self(), SCHED_OTHER, &sp); setpriority(PRIO_PROCESS, (id_t)syscall(__NR_gettid), 10);
    static hud_in in = { .used = -1, .cpu = -1, .temp = -99, .rtt = -1, .rmax = -1, .out = -1, .cap = -1 }; int want = 0, had = 0; int64_t up = 0; int64_t lease = 0, ping = 0, seen = 0, tick = 0, told = 0; int got = 0; hud_init();
    for (;; usleep(50000)) {
        int64_t now = ms(), l = __atomic_load_n(&last, __ATOMIC_RELAXED); char t[300] = "", h[4][200]; int nh, alive; static int allow = 3, inrace, debug;
        pthread_mutex_lock(&mu); int s = setup; setup = 0; if (fresh) { memcpy(t, reading, sizeof t); got += fresh; fresh = 0; }
        in.rtt = rtt; in.lost = lost; in.rmin = rmin; in.rmax = rmax; in.out = bout; in.back = bin; in.cap = cap; in.lim = lim; in.mode = mode; in.share = share; in.need = need; in.need_bps = their_need(by); snprintf(in.by, sizeof in.by, "%s", list_label(by)); alive = linked; linked = 0; in.testing = testing; memcpy(in.limits, limits, sizeof limits); nh = nheard; memcpy(h, heard, sizeof h); nheard = 0; in.recording = rec; snprintf(in.file, sizeof in.file, "%s", file); pthread_mutex_unlock(&mu);
        if (s) {
            char pos[16] = "Left", card[16] = "Off"; H->cfg_get(NULL, "hud_position", pos, sizeof pos); H->cfg_get(NULL, "card", card, sizeof card); hud_hide();
            O.on = O.fonts && strcmp(card, "Off"); O.mini = !strcmp(card, "Small"); O.w = O.mini ? HUD_MW : HUD_W; O.h = O.mini ? HUD_MH : HUD_H;
            if (O.mini) { O.x = hud_mini_x(cfg("small_x", 50), TG_SCREEN_W); O.y = TG_SCREEN_H - O.h - 4; }
            else { O.x = strstr(pos, "Right") ? TG_SCREEN_W - O.w - 60 : 60; O.y = (TG_SCREEN_H - O.h) / 2; }
            if (O.on && seen && now - seen < 3000) hud_show(&in);      /* follows the slider at once */
        }
        for (int i = 0; i < nh; i++) TG_LOG(H, TG_INFO, "speed test: %s", h[i]);
        /* once per switching on (or per start of the goggles with it on), when the link has been up for 10 s */
        if (s) { __atomic_store_n(&gyro_on, cfg("gyro", 1) != 0, __ATOMIC_RELAXED); gyro_always = cfg("gyro_always", 0) != 0; int w = cfg("speed_test", 0), g = cfg("stats_debug", 0) != 0; if (g != debug) { debug = g; lease = 0; } allow = cfg("share", 3); inrace = cfg("race", 0) != 0; __atomic_store_n(&race_allowed, inrace, __ATOMIC_RELAXED); if (w && !had) want = 1; if (!w) want = 0; had = w; }
        if (!l || now - l > 3000) up = 0; else if (!up) up = now;
        race_turn(now);
        if (want && up && now - up > 10000 && f4peer_send_urgent(P, F4CH_SPEED, (const uint8_t *)"go", 2, now)) { want = 0; TG_LOG(H, TG_INFO, "speed test: asked for"); }
        /* the user's limit goes first and always: without it the O4 allows itself 1 % */
        if (l && now - l < 3000 && (s || now >= ping)) { char q[20]; int n = snprintf(q, sizeof q, "share=%d,race=%d", allow, inrace); if (f4peer_send_urgent(P, F4CH_LINK, (const uint8_t *)q, n, now)) ping = now + (allow ? 1000 : 5000); }
        /* the gyro is leased as well, while a mod here listens to it */
        { static int64_t until, at; if (until && now - at > 1000 && us64() - __atomic_load_n(&sv_live_us, __ATOMIC_RELAXED) > 1500000) until = 1;      /* asked, and nothing came: the mod may not have been there yet */
          int go = __atomic_load_n(&gyro_on, __ATOMIC_RELAXED) && (gyro_always || __atomic_load_n(&sv_watched, __ATOMIC_RELAXED)) && allow; if (!l || now - l > 3000) until = 0; else if (go ? now >= until : until > 0) { if (to_mod(GYRO, go ? "{\"for\":10}" : "{\"for\":0}", now))  { until = go ? now + 4000 : 0; at = now; } } }
        if (alive && !in.testing) {          /* a new report of the O4, once a second: what the last ten used of what they could */
            static int o10[10], l10[10], k10, had_test; static int64_t over; if (*in.limits && !had_test) over = now; had_test = *in.limits != 0; if (had_test && now - over > 30000) { pthread_mutex_lock(&mu); *limits = 0; pthread_mutex_unlock(&mu); }
            long long o = 0, m = 0; o10[k10] = in.out > 0 ? in.out : 0; l10[k10] = in.mode == 3 ? 0 : in.lim; k10 = (k10 + 1) % 10; for (int i = 0; i < 10; i++) { o += o10[i]; m += l10[i]; } in.used = m ? (int)(o * 100 / m) : -1; { int c = 0; for (int i = 0; i < 10; i++) c += l10[i] > 0; in.used_bps = c ? (int)(o / c) : 0; in.room_bps = c ? (int)(m / c) : 0; }
        }
        if (!O.on) { hud_hide(); continue; }
        if (l && now - l < 3000 && allow && !O.mini) {          /* the readings are leased: without this they end by themselves */
            if (now >= lease) { if (to_mod("au_stats", debug ? "{\"every\":250,\"for\":8}" : "{\"every\":1000,\"for\":8}", now)) lease = now + 4000; }
        }
        if (now - tick >= 2000) { in.rate10 = tick ? (int)(got * 10000LL / (now - tick)) : 0; __atomic_add_fetch(&readings, got, __ATOMIC_RELAXED); got = 0; tick = now; }
        if (*t) { seen = now; hud_parse(&in, t); hud_push(&in); hud_show(&in); }
        else if (alive && in.mode != 3 && (O.mini || (O.map && in.mode == 2))) { seen = now; hud_show(&in); }      /* the small card lives on the link's own figures; the big one says so when a weak link holds it back */
        else if (O.map && now - seen > 3000) { hud_hide(); in.n = 0; }
        if (seen && now - told > 30000) { told = now; TG_LOG(H, TG_INFO, "live card: %d readings, round trip %d ms (%d-%d), %d%% lost, %d B/s out, %d back, radio %d kbit/s, limit %d B/s mode %d%s", readings, in.rtt, in.rmin, in.rmax, in.lost, in.out, in.back, in.cap, in.lim, in.mode, O.map ? "" : ", not shown"); }
    }
    return NULL;
}
EXPORT void tg_mod_changed(int what) { if (what == TG_CHANGED_CONFIG) { pthread_mutex_lock(&mu); setup = 1; pthread_mutex_unlock(&mu); } }

/* --- which mods use the link, and which of them the user switched off (list.h). Once a second --- */
static mod_list ML; static int64_t ml_ms;
static void one_of_ours(void *u, const char *name, long long bytes) { (void)u; list_mod *m = list_get(&ML, name); if (m) m->g = (m->g > 0 ? m->g : 0) + (int)(bytes * 1000 / ml_ms); }
static char offs[F4M_LIST], tops[F4M_LIST];
static int chosen(const char *file, char *list) {      /* 1 = the user changed it */
    char path[256]; struct stat s = { 0 }; static struct timespec was[2]; static int known[2]; int k = list == tops, n = H->path(TG_PATH_KIND_DATA, NULL, path, 200); if (n < 0) return 0;
    snprintf(path + n, sizeof path - (size_t)n, "/%s", file); if (stat(path, &s)) memset(&s, 0, sizeof s);
    if (known[k] && !memcmp(&was[k], &s.st_mtim, sizeof *was)) return 0;
    known[k] = 1; was[k] = s.st_mtim; list_load(path, list, F4M_LIST); list_clean(list); return 1;
}
static void mods_turn(void) {
    static char in[sizeof theirs], out[LIST_MAX * 64]; static int64_t told, wrote; static unsigned turn; int64_t now = ms();
    if (chosen(LIST_OFF, offs)) { sv_offs(offs); told = 0; if (*offs) TG_LOG(H, TG_INFO, "switched off by the user: %s", offs); }
    if (chosen(LIST_TOP, tops)) told = 0;
    int64_t l = __atomic_load_n(&last, __ATOMIC_RELAXED); pthread_mutex_lock(&mu); int silent = mode == 3; memcpy(in, theirs, sizeof in); int here = l && now - l < 3000 && theirs_at && now - theirs_at < 15000; pthread_mutex_unlock(&mu);
    if (l && now - l < 3000 && !silent && (!told || now - told >= 5000)) { static char q[2 * F4M_LIST + 16]; int n = snprintf(q, sizeof q, "off=%s;top=%s", offs, tops); if (f4peer_send_urgent(P, F4CH_MODS, (const uint8_t *)q, n, now)) told = now; }
    if (turn++ % 2) return;
    ml_ms = wrote && now > wrote ? now - wrote : 1000; wrote = now; ML.n = 0; sv_each(one_of_ours, NULL);
    char *save = NULL, *p = here ? strtok_r(in, ";", &save) : NULL; int room = p ? atoi(p) : 0;
    while (p && (p = strtok_r(NULL, ";", &save))) {
        char name[F4M_NAME]; int b, w, st; char *c = strchr(p, ':'); if (!c || !f4m_name(name, p, (int)(c - p)) || sscanf(c, ":%d:%d:%d", &b, &w, &st) != 3) continue;
        list_mod *m = list_get(&ML, name); if (m) { m->o = (m->o > 0 ? m->o : 0) + b; m->need += w; }
    }
    {   /* what each took, for the time when it is idle. Written when that changed clearly, and at most once a minute */
        static mod_list known; static int64_t kept; static int got, dirty_use; char path[256]; int n = H->path(TG_PATH_KIND_DATA, NULL, path, 200); if (n > 0) snprintf(path + n, sizeof path - (size_t)n, "/%s", LIST_USE);
        if (n > 0 && !got) { got = 1; list_last(&known, path, 1); }
        for (int i = 0; i < ML.n; i++) {
            const list_mod *m = &ML.m[i]; int v = m->need > 0 ? m->need : (m->g > 0 ? m->g : 0) + (m->o > 0 ? m->o : 0); list_mod *k = v > 0 ? list_get(&known, m->name) : NULL; if (!k) continue;
            if (m->need <= 0 && v < k->last - k->last / 64) v = k->last - k->last / 64;      /* without a need: the most it sent, slowly forgotten */
            if (!k->g || abs(v - k->g) > k->g / 5) { dirty_use = 1; }
            k->last = v;
        }
        if (n > 0 && dirty_use && (!kept || now - kept > 60000)) {
            static char t[LIST_MAX * 64]; int z = 0; for (int i = 0; i < known.n; i++) { known.m[i].g = known.m[i].last; z += snprintf(t + z, sizeof t - (size_t)z, "%s\t%d\n", known.m[i].name, known.m[i].last); }      /* g: as it is in the file */
            if (!list_store(path, t)) dirty_use = 0;
            kept = now;
        }
    }
    int n = snprintf(out, sizeof out, "%d\n", room); for (int i = 0; i < ML.n; i++) n += snprintf(out + n, sizeof out - (size_t)n, "%s\t%d %d %d\n", ML.m[i].name, ML.m[i].g, ML.m[i].o, ML.m[i].need);
    list_store(LIST_FILE, out);
}

static void *status(void *arg) {
    (void)arg; char path[256], self[96] = "", text[640], f[128]; int up = -1;
    if (H->path(TG_PATH_KIND_RUN, NULL, path, sizeof path - 8) < 0) return NULL;
    strcat(path, "/status"); tg_status_self(self, sizeof self); static char stored[640]; int64_t gyro_said = ms();
    for (;; sleep(1)) {
        { int w = __atomic_exchange_n(&sv_late, 0, __ATOMIC_RELAXED), k = __atomic_exchange_n(&sv_lates, 0, __ATOMIC_RELAXED); if (k) TG_LOG(H, TG_INFO, "live data came late: %d messages, up to %d ms, the first %d ms ago", k, w / 1000, (int)((us64() - __atomic_load_n(&sv_late_at, __ATOMIC_RELAXED)) / 1000)); }
        mods_turn(); radio_clock(); int64_t l = __atomic_load_n(&last, __ATOMIC_RELAXED); int now = l && ms() - l < 6000, r, ch;
        pthread_mutex_lock(&mu); static const char *was_y; const char *y = why(now, mode); int ny = y != was_y; ch = dirty || now != up || ny; was_y = y; dirty = 0; r = rec; int off = mode == 3, nd = need, nk = their_need(by), sh = share, li = lim; char who[25]; snprintf(who, sizeof who, "%s", list_label(by)); memcpy(f, file, sizeof f); pthread_mutex_unlock(&mu);
        if (ms() - gyro_said >= 30000) {      /* shows afterwards whether it really ran all the time, whatever was on the screen */
            int c = __atomic_exchange_n(&sv_n, 0, __ATOMIC_RELAXED), o = __atomic_exchange_n(&sv_old, 0, __ATOMIC_RELAXED), p = __atomic_exchange_n(&sv_pause, 0, __ATOMIC_RELAXED);
            if (c) TG_LOG(H, TG_INFO, "camera gyro, last %d s: %d messages, at most %d ms old, longest pause %d ms, %s", (int)((ms() - gyro_said) / 1000), c, o / 1000, p / 1000, __atomic_load_n(&sv_watched, __ATOMIC_RELAXED) ? "a mod listens" : "kept running");
            gyro_said = ms();
        }
        if (ch && (now != up || ny || *f)) { f4p_stats s = f4peer_stats(P); { int c1, l1; radio_state(&c1, &l1); TG_LOG(H, TG_INFO, "messages: %s; DJI says connected %d, mode %d", y, c1, l1); } TG_LOG(H, TG_INFO, "link %s, received %u, sent %u, bad %u, %s %s", now ? "up" : "down", s.delivered, s.sent, s.bad, r ? "recording" : *f ? "last" : "", f); }
        up = now;
        snprintf(text, sizeof text, "%stone=%s\nvalue=%s\ndetail=%s\n", self, !up ? "grey" : r ? "red" : "green", *y == 'r' ? "Off in Race Mode" : *y == 's' ? "No messages" : *y == 'w' ? "Starting in Race Mode" : !up ? "No air unit" : off ? "Messages off (0%)" : r ? "Recording" : "Connected", *y == 'r' ? "On purpose. To change it: Enable during Race Mode" : *y == 's' ? "An air unit is connected, but sends no messages" : *y == 'w' ? "Waiting for the air unit. If this stays, turn Race Mode off once" : !up ? "Not connected" : r ? f : "Not recording");
        if (up && !nd && li > 0 && *y == 'o') { char q[24]; kbps(q, sizeof q, (li + 625) / 1250 * 1250); size_t z = strlen(text); snprintf(text + z - 1, sizeof text - z + 1, ". %d%% allows %s now\n", sh, q); }
        char qn[24]; kbps(qn, sizeof qn, nk);
        if (up && nd) snprintf(text, sizeof text, "%stone=amber\nvalue=Needs more\ndetail=%s needs %s: set the allowable bandwidth to %d%%, or change the order\n", self, who, nk > 0 ? qn : "more", nd);
        if (strcmp(text, stored)) { strcpy(stored, text); tg_status_store(path, text); }
    }
}

static void now_state(sv_state *s) {      /* for the mods: what this end may send */
    int64_t l = __atomic_load_n(&last, __ATOMIC_RELAXED); pthread_mutex_lock(&mu); *s = (sv_state){ l && ms() - l < 3000, BACK_BPS, mode, share, NULL }; pthread_mutex_unlock(&mu); s->why = why(s->up, s->mode); if (*s->why == 'r') s->up = 0;
    if (!s->up || s->mode == 3) s->lim = 0;
}
EXPORT int tg_mod_init(const tg_host *h) {
    if (h->cfg_get(NULL, "enabled", (char[8]){ 0 }, 8) < 0) return 0;
    H = h; if (!cfg("enabled", 1)) { H = NULL; return 0; }
    f4p_config c = { .deliver = deliver, .result = sv_result, .bytes_per_s = BACK_BPS }; int u = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
    if (u >= 0) { if (read(u, &c.session, 4) != 4) c.session = 0; close(u); }
    c.session |= 1; P = f4peer_new(&c);
    pthread_t t; if (!P || pthread_create(&t, NULL, status, NULL)) return -1;
    sv_watch = f4link_hash(GYRO); if (sv_start(P, ms, now_state)) TG_LOG(h, TG_WARN, "no local socket: other mods can't use the link");
    pthread_detach(t); if (!pthread_create(&t, NULL, hud, NULL)) pthread_detach(t);
    TG_LOG(h, TG_INFO, "ready, command %02x/%02x", set, cmd); return 0;
}
