/* SPDX-License-Identifier: AGPL-3.0-or-later
 * The whole goggles mod against the real f4linkd (-DSIM), on a PC: whole <folder> <seconds> <out.ppm>. The folder
 * holds assets/. It answers questions on $F4_SIM as dji_glasses' bus thread would, half way takes the overlay
 * away, and at the end writes the frame core.display would show.
 * whole <folder> gyro <seconds>: only answers, for gyro.c; <folder>/cfg_<key> are the settings. */
#include "../link.c"
#include <stdarg.h>
#include <sys/socket.h>
#include <sys/un.h>
static const char *dir, *pos = "Left", *card = "Full", *at = "50", *debug = "0";
static void t_log(char l, const char *c, const char *f, ...) { va_list a; va_start(a, f); printf("%c %s: ", l, c); vprintf(f, a); printf(" [%lld]\n", (long long)ms()); fflush(stdout); va_end(a); }
static int t_cfg(const char *m, const char *k, char *o, int n) { (void)m; char p[300]; snprintf(p, sizeof p, "%s/cfg_%s", dir, k); FILE *f = fopen(p, "r"); if (f) { int r = (int)fread(o, 1, (size_t)n - 1, f); fclose(f); o[r] = 0; return r; } return snprintf(o, n, "%s", !strcmp(k, "hud_position") ? pos : !strcmp(k, "card") ? card : !strcmp(k, "small_x") ? at : !strcmp(k, "stats_debug") ? debug : "1"); }
static int t_path(int kind, const char *m, char *o, int n) { (void)m; return snprintf(o, n, kind == TG_PATH_KIND_RUN ? "%s/run/ramiss_au_comms" : "%s", dir); }
/* as DJI's menu thread does with the thread for messages, only more often */
extern int bus_flags; static pthread_mutex_t menu = PTHREAD_MUTEX_INITIALIZER;
static void *freeze(void *u) { (void)u; for (;;) { usleep(1700000); pthread_mutex_lock(&menu); usleep(400000); pthread_mutex_unlock(&menu); } return NULL; }
static void bus_thread(void) { if (bus_flags == 2) return; pthread_mutex_lock(&menu); pthread_mutex_unlock(&menu); }
static void *one(void *x) {
    int fd = (int)(intptr_t)x, n; uint8_t q[1100], o[1 + F4B_MAX]; static f4probe b; static pthread_mutex_t bm = PTHREAD_MUTEX_INITIALIZER;
    while ((n = recv(fd, q, sizeof q, 0)) > 0) {
        o[0] = 0; __atomic_store_n(&last, ms(), __ATOMIC_RELAXED);
        if (f4v_is(q + 1, n - 1)) { bus_thread(); if (!q[0]) usleep(1000); static uint16_t sq; uint16_t s = __atomic_add_fetch(&sq, 1, __ATOMIC_RELAXED); int two = rand() % 50 == 0, r = 0; for (int i = 0; i <= two; i++) if (!again(s, q + 1, (uint32_t)n - 1)) r = live_in(q + 1, n - 1, o + 1);      /* as DJI's library: some of them twice */ if (!q[0]) { usleep(1000); send(fd, o, r + 1, MSG_NOSIGNAL); } continue; }
        /* 5 of 100 lost, but none beside the speed test: its steps last 0.3 s here (2 to 5 s on a unit), so waiting for one lost answer would leave a step without any */
        static int64_t speed_at; if (f4b_is(q + 1, n - 1)) __atomic_store_n(&speed_at, ms(), __ATOMIC_RELAXED);
        if (!q[0]) { usleep(8000 + rand() % 9000); if (!f4b_is(q + 1, n - 1) && ms() - __atomic_load_n(&speed_at, __ATOMIC_RELAXED) > 1000 && rand() % 100 < 5) { t_log('I', "radio", "lost one"); continue; } }
        int r; if (f4b_is(q + 1, n - 1)) { pthread_mutex_lock(&bm); r = f4probe_input(&b, q + 1, n - 1, us(), o + 1); pthread_mutex_unlock(&bm); } else r = f4peer_answer(P, q + 1, n - 1, o + 1, F4PEER_ANSWER, ms());
        if (!q[0]) send(fd, o, r + 1, MSG_NOSIGNAL);
    }
    close(fd); return NULL;
}
static void *serve(void *u) {
    (void)u; struct sockaddr_un a = { .sun_family = AF_UNIX }; snprintf(a.sun_path, sizeof a.sun_path, "%s", getenv("F4_SIM")); unlink(a.sun_path);
    int l = socket(AF_UNIX, SOCK_SEQPACKET, 0); if (bind(l, (struct sockaddr *)&a, sizeof a) || listen(l, 4)) exit(9);
    for (int fd; (fd = accept(l, NULL, NULL)) >= 0; ) { pthread_t t; if (!pthread_create(&t, NULL, one, (void *)(intptr_t)fd)) pthread_detach(t); }
    return NULL;
}
static int shown(void) { char p[300]; struct stat st; snprintf(p, sizeof p, "%s/run/display/overlay", dir); return !stat(p, &st) && st.st_size == (off_t)FRAME_LEN; }
static int sim_race(void) {      /* unasked, to the O4's side; the first one is lost on the radio */
    static int first = 1; if (first) { first = 0; return 0; }
    struct sockaddr_un a = { .sun_family = AF_UNIX }; snprintf(a.sun_path, sizeof a.sun_path, "%s.o4", getenv("F4_SIM")); uint8_t b[F4V_RACE_LEN]; f4v_race(b, 1);
    int f = socket(AF_UNIX, SOCK_DGRAM, 0), r = sendto(f, b, sizeof b, 0, (struct sockaddr *)&a, sizeof a) == sizeof b ? 0 : -1; close(f); return r;
}
int main(int c, char **v) {
    if (c < 4) return 2;
    dir = v[1]; int s = atoi(v[2]); const tg_host h = { .sdk = "1.11.0", .mod_id = "ramiss_au_comms", .log = t_log, .cfg_get = t_cfg, .path = t_path };
    race_out = sim_race; if (tg_mod_init(&h)) return 3;
    if (shown()) return 4;
    pthread_t t; pthread_create(&t, NULL, serve, NULL);
    if (!strcmp(v[2], "gyro")) { void *b = NULL; if (duss_event_create_client(NULL, HOST_GLASS, NULL, NULL, NULL, &b) || duss_event_start_client(b)) return 14; pthread_create(&t, NULL, freeze, NULL); }
    if (!strcmp(v[2], "gyro")) {      /* DJI's files on the goggles: <folder>/timesync, and <folder>/wlm which gyro.c changes */
        if (fork() == 0) { char a[300], b[310]; snprintf(a, sizeof a, "%s/timesync", dir); snprintf(b, sizeof b, "%s.n", a); for (int i = 0;; i++, sleep(1)) { if (getppid() == 1) _exit(0); FILE *f = fopen(b, "w"); if (!f) _exit(1); int64_t t = f4_chip_us(); fprintf(f, "PPS device type: slave.\nNo Index\n0 5 77 0 1000 -923 0 First data\n"); for (int k = 5; k >= 0; k--) { int64_t l = t - 1000000LL * k - 200000, d = (i + k) % 3 * 20 - 20; fprintf(f, "%d\t%d\t%lld\t0\t%lld\t%lld\t0\n", 6 - k, i - k + 100, (long long)(l + d), (long long)l, (long long)d); } fclose(f); rename(b, a); } } for (int i = atoi(v[3]); i--; sleep(1)) tg_mod_changed(TG_CHANGED_CONFIG); return 0; }
    int n = s / 2 - 18; sleep(12); int a = readings; sleep(6); int b = readings; debug = "1"; tg_mod_changed(TG_CHANGED_CONFIG); sleep(n); int e = readings;
    printf("AU Stats: %d readings in 6 s, debug: %d in %d s\n", b - a, e - b, n); if (b - a < 3 || b - a > 9 || e - b < 2 * n) { puts("FAIL how often AU Stats sends"); return 12; }
    if (!shown()) { puts("FAIL no card"); return 5; }
    pos = "Right"; tg_mod_changed(TG_CHANGED_CONFIG); sleep(1); char p[300]; snprintf(p, sizeof p, "%s/run/display/overlay", dir); FILE *f = fopen(p, "rb"); static uint32_t px[HUD_W * HUD_H]; tg_popup_hdr k;
    if (!f || fread(&k, sizeof k, 1, f) != 1 || k.x < 960) { puts("FAIL not moved"); return 6; } fclose(f);
    card = "Small"; tg_mod_changed(TG_CHANGED_CONFIG); sleep(3); int mid = -1, end = -1, w = 0, y = 0;
    if ((f = fopen(p, "rb"))) { if (fread(&k, sizeof k, 1, f) == 1) { mid = k.x; w = k.w; y = k.y + k.h; } fclose(f); }
    at = "100"; tg_mod_changed(TG_CHANGED_CONFIG); usleep(400000); if ((f = fopen(p, "rb"))) { if (fread(&k, sizeof k, 1, f) == 1) end = k.x; fclose(f); }
    printf("small card: %d wide, middle at %d, right at %d, lower edge %d\n", w, mid, end, y); if (w != HUD_MW || mid != (1920 - HUD_MW) / 2 || end != 1920 - HUD_MW || y > 1080 || y < 1060) { puts("FAIL small card"); return 10; }
    card = "Off"; tg_mod_changed(TG_CHANGED_CONFIG); sleep(1); if (!stat(p, &(struct stat){ 0 })) { puts("FAIL not off"); return 11; }
    card = "Full"; tg_mod_changed(TG_CHANGED_CONFIG); sleep(1);
    sleep(s - s / 2); if (!(f = fopen(p, "rb")) || fread(&k, sizeof k, 1, f) != 1 || fread(px, sizeof px, 1, f) != 1) return 7; fclose(f);
    f = fopen(v[3], "wb"); fprintf(f, "P6 %d %d 255\n", HUD_W, HUD_H); for (int i = 0; i < HUD_W * HUD_H; i++) { uint32_t q = hud_over(0xff406890, px[i]); fputc(q >> 16, f); fputc(q >> 8, f); fputc(q, f); } fclose(f);
    system("pkill -STOP -x sim-f4linkd"); sleep(5); int gone = !shown(); system("pkill -CONT -x sim-f4linkd"); sleep(5); printf("card gone without the O4: %d, back: %d\n", gone, shown()); return gone && shown() ? 0 : 8;
}
