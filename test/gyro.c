/* SPDX-License-Identifier: AGPL-3.0-or-later
 * A mod on the goggles that reads the gyro, through the whole chain: gyro <folder with the settings> <log of au_gyro> */
#include "../f4/au_gyro.h"
#include <fcntl.h>
#include <time.h>
static int64_t us(void) { struct timespec t; clock_gettime(CLOCK_BOOTTIME, &t); return t.tv_sec * 1000000LL + t.tv_nsec / 1000; }
static int bad; static void is(int ok, const char *s) { printf("%s gyro: %s\n", ok ? "ok  " : "FAIL", s); fflush(stdout); bad |= !ok; }
static void set(const char *dir, const char *k, const char *v) { char p[300], q[310]; snprintf(p, sizeof p, "%s/cfg_%s", dir, k); snprintf(q, sizeof q, "%s.n", p); FILE *f = fopen(q, "w"); if (f) { fputs(v, f); fclose(f); rename(q, p); } }
static int count(const char *file, const char *what) { char l[300]; int n = 0; FILE *f = fopen(file, "r"); while (f && fgets(l, sizeof l, f)) n += !strncmp(l, what, strlen(what)); if (f) fclose(f); return n; }
static int up_to(const void *a, const void *b) { return *(const int *)a - *(const int *)b; }
static f4link_msg m; static au_gyro g; static int age[4000], off[4000], took[4000], n, each, untimed, frames; static au_gyro_track K; static int fixed[4]; static double fixworst;
static int twice; static uint32_t lost0, lost1, miss0, gaps, odd;
/* listens for s seconds; off: by how much t_us is wrong, told by the orientation itself */
static void hear(int fd, double s) {
    n = each = untimed = frames = 0; gaps = odd = 0; miss0 = g.missed; int64_t before = 0; for (int64_t end = us() + (int64_t)(s * 1e6); us() < end && n < 4000; ) {
        if (f4link_recv(fd, &m, 100) != 1 || !au_gyro_read(&m, &g)) continue;
        int64_t now = us(); if (!g.live.t_us) { untimed++; continue; }
        static int64_t newest; if (g.live.t_us <= newest) twice++; newest = g.live.t_us;
        if (before) { gaps += (uint32_t)(g.gap > 0 ? g.gap : 0); if (g.gap < 0 || llabs(g.s[0].t_us - before - (int64_t)(g.gap + 1) * g.step_us) > 600) odd++; }
        else miss0 = g.missed;
        before = g.live.t_us; au_gyro_add(&K, &g); { float o[4]; int64_t t = us() - AU_GYRO_DELAY; int r = au_gyro_at(&K, t, o, NULL); fixed[r]++; if (r) { double e = fmod(atan2(o[3], o[0]) / M_PI * 4e6 - (double)(t % 4000000), 4e6); if (e > 2e6) e -= 4e6; if (e < -2e6) e += 4e6; if (fabs(e) > fixworst) fixworst = fabs(e); } } const float *q = g.s[g.n - 1].q; double a = atan2(q[3], q[0]) / M_PI * 4e6, d = fmod(a - (double)(g.live.t_us % 4000000), 4e6); if (d > 2e6) d -= 4e6; if (d < -2e6) d += 4e6;      /* half a turn of q is a whole one of the camera */
        if (!n) lost0 = g.live.lost;
        lost1 = g.live.lost; age[n] = (int)(now - g.live.t_us); took[n] = (int)g.live.took_us; off[n++] = (int)d; each += g.n; frames += llabs(g.live.t_us - g.frame_us - 25000) < 3000;
    }
    qsort(age, (size_t)n, sizeof *age, up_to); qsort(off, (size_t)n, sizeof *off, up_to); qsort(took, (size_t)n, sizeof *took, up_to);
}
static void byte(const char *file, int at, int x) { uint8_t b = (uint8_t)x; const char *p = file; int f = open(p, O_WRONLY); if (f >= 0) { if (pwrite(f, &b, 1, at) != 1) bad = 1; close(f); } }
static int says(int fd, const char *why, int up, double s) { f4link_status x; for (int64_t end = us() + (int64_t)(s * 1e6); us() < end; ) if (f4link_recv(fd, &m, 100) == 1 && f4link_state(&m, &x) && !strcmp(x.why, why) && x.up == up) return 1; return 0; }
int main(int c, char **v) {
    if (c < 3) return 2;
    int fd = -1; for (int i = 0; i < 100 && fd < 0; i++) { fd = f4link_open("gyro_user"); if (fd < 0) usleep(100000); } if (fd < 0) return 1;
    char wlm[300], shm[300]; snprintf(wlm, sizeof wlm, "%s/wlm", v[1]); snprintf(shm, sizeof shm, "%so/shm", v[1]);
    set(v[1], "race", "0"); sleep(7); is(count(v[2], "gyro on") == 0, "not read while nobody listens");
    int st = f4link_open("states"); f4link_listen(st, "link"); is(says(st, "ok", 1, 3), "the link says: ok");
    byte(wlm, 482, 2); is(says(st, "race", 0, 2), "Race Mode: says that messages are off on purpose"); byte(wlm, 482, 1); is(says(st, "ok", 1, 2), "and that they are back");
    set(v[1], "race", "1"); sleep(2); byte(wlm, 482, 2); is(!says(st, "race", 0, 1.5), "Race Mode with permission: not called off"); byte(wlm, 482, 1); set(v[1], "race", "0"); sleep(2);
    byte(shm, 482, 2); byte(wlm, 482, 2); is(says(st, "race", 0, 2), "Race Mode at both ends: off on purpose"); sleep(4);
    set(v[1], "race", "1"); is(says(st, "wait", 0, 3), "enabled during Race Mode: the air unit has yet to learn it"); is(says(st, "ok", 1, 5), "it learns it, though it is silent and the goggles may only answer");
    is(!says(st, "race", 0, 3), "and it stays on"); set(v[1], "race", "0"); is(says(st, "race", 0, 6), "disabled again"); byte(shm, 482, 1); byte(wlm, 482, 1); is(says(st, "ok", 1, 8), "Race Mode over: messages again"); close(st);
    f4link_listen(fd, "au_gyro"); int64_t t = us(); int none = 0; for (;;) { hear(fd, .1); if (n || ++none >= 40) break; }      /* the question for it can get lost a few times: 5 % do here */
    is(n > 0, "comes when a mod listens"); printf("     the first came after %.1f s\n", (us() - t) / 1e6); untimed = 0; hear(fd, 1.5); printf("     without a time: the first %d\n", untimed);
    hear(fd, 5); if (!n) { is(0, "keeps coming"); return 1; }
    printf("     %d messages in 5 s, %d orientations, %u lost; at the mod after %d us (99 %%: %d), until AU Comms %d; t_us wrong by %d us (1 %%: %d, 99 %%: %d), said +-%u; typical %u, worst %u\n", n, each, lost1 - lost0, age[n / 2], age[n * 99 / 100], took[n / 2], off[n / 2], off[n / 100], off[n * 99 / 100], g.live.clock_us, g.live.typical_us, g.live.worst_us);
    printf("     at 7 ms: %d times known, %d not, wrong by %.0f us at most\n", fixed[1] + fixed[2], fixed[0], fixworst); is(fixed[1] + fixed[2] > 940 && fixed[0] < 20 && fixworst < 1000, "one delay for every reading");
    is(n > 940 && each == 5 * n, "200 messages a second with 5 orientations each"); is(lost1 - lost0 < 10, "nothing lost on the way");
    printf("     readings missing: %u, gaps that do not fit the times: %u\n", gaps, odd); is(gaps >= 20 && gaps <= 30 && gaps == g.missed - miss0 && !odd, "each gap is told: one message a second is missed on the O4");
    is(abs(off[n / 2]) < 1500 && off[n * 99 / 100] - off[n / 100] < 1500, "the time belongs to the orientation, and does not jump"); is(age[n / 2] < 12000 && age[n / 2] >= took[n / 2], "fast"); is(took[n - 1] < 100000, "also while DJI's menu stands still"); is(g.live.clock_us == 100, "the clocks come from the radio, not from the round trip"); is(frames > n * 9 / 10, "start of the picture");
    set(v[1], "share", "1"); sleep(4); hear(fd, .1); printf("     after a pause of 4 s: %d messages at once\n", n); is(n > 0 && n < 80, "a mod that paused is kept, and gets little old data"); hear(fd, 3); printf("     with 1 %%: %d messages in 3 s, %d orientations\n", n, each); is(n > 540 && each == n, "little room: the newest orientation only, as often");
    set(v[1], "gyro", "0"); sleep(3); hear(fd, .1); hear(fd, 1.4); is(!n && !untimed && count(v[2], "gyro off") == 1, "switched off by the user: silent, and not read either");
    set(v[1], "gyro", "1"); sleep(2); hear(fd, 1); is(n > 100, "switched on again"); close(fd); sleep(3); is(count(v[2], "gyro off") == 2, "ends when the last listener leaves");
    int on = count(v[2], "gyro on"); set(v[1], "gyro_always", "1"); sleep(3); is(count(v[2], "gyro on") == on + 1, "kept running: sent though nobody listens"); int f2 = -1; t = us(); while (!au_gyro_next(&f2, "late", &m, &g, 100) && us() - t < 3000000) { } printf("     and at a mod after %d ms\n", (int)((us() - t) / 1000)); is(us() - t < 200000, "then a mod gets it at once"); close(f2);
    char u[300], l[100]; int known = 0; snprintf(u, sizeof u, "%s/mods_use", v[1]); FILE *f = fopen(u, "r"); while (f && fgets(l, sizeof l, f)) known |= !strcmp(l, "au_gyro\t14000\n") || !strcmp(l, "au_gyro\t7500\n"); if (f) fclose(f); is(known, "what it takes is remembered"); is(!twice, "nothing comes twice"); return bad;
}
