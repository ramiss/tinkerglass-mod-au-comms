/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Cam Gyro Diag: values and delay. A program of its own that reads the gyro as any other mod would (f4/au_gyro.h), so the
 * delay it shows is the whole way: from the motion chip's time to a mod on the goggles. */
#include "tgc.h"
#include "tg_ui.h"
#include "f4/au_gyro.h"
#include <pthread.h>
#include <sched.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <time.h>
#define RING 4096
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER; static struct { int age, took; } R[RING]; static unsigned n; static au_gyro G; static float turn[3]; static int64_t heard; static int linked; static f4link_status L = { .up = 0, .why = "none" };
/* what arrives, for comparing it with the videos afterwards: 32 bytes per orientation */
typedef struct { int64_t t_us, came_us; uint32_t frame; float q[3]; } __attribute__((packed)) kept;      /* q: x y z, w = sqrt(1 - ...) and positive */
static kept *mem; static unsigned room, saved;      /* kept in memory first: whoever writes a file in the thread that reads misses messages, the memory of the goggles can take 0.3 s */
static int64_t us(void) { struct timespec t; clock_gettime(CLOCK_BOOTTIME, &t); return t.tv_sec * 1000000LL + t.tv_nsec / 1000; }
static void *reader(void *a) {
    (void)a; static f4link_msg m; static au_gyro g; int fd = -1;
    for (;;) {
        if (fd < 0) { if ((fd = f4link_open("gyro_test")) < 0) { sleep(1); continue; } f4link_listen(fd, "link"); f4link_listen(fd, "au_gyro"); __atomic_store_n(&linked, 1, __ATOMIC_RELAXED); }
        int r = f4link_recv(fd, &m, 1000); if (r < 0) { close(fd); fd = -1; __atomic_store_n(&linked, 0, __ATOMIC_RELAXED); continue; }
        int64_t now = us(); if (r != 1) continue;
        { f4link_status s; if (f4link_state(&m, &s)) { pthread_mutex_lock(&mu); L = s; pthread_mutex_unlock(&mu); } }
        if (!au_gyro_read(&m, &g)) continue;
        pthread_mutex_lock(&mu); if (G.n && g.live.t_us > G.live.t_us) au_gyro_rate(G.s[G.n - 1].q, g.s[g.n - 1].q, g.live.t_us - G.live.t_us, turn);
        for (int i = 0; mem && i < g.n && saved < room; i++) { const float *q = g.s[i].q, k = q[0] < 0 ? -1 : 1; kept r = { g.s[i].t_us, now, g.frame, { k * q[1], k * q[2], k * q[3] } }; mem[saved] = r; __atomic_store_n(&saved, saved + 1, __ATOMIC_RELEASE); }
        G = g; heard = now; if (g.live.t_us) { R[n % RING].age = (int)(now - g.live.t_us); R[n % RING].took = (int)g.live.took_us; n++; } pthread_mutex_unlock(&mu);
    }
    return NULL;
}
static int up_to(const void *a, const void *b) { return *(const int *)a - *(const int *)b; }
/* Saving is a process of its own, so that the page can be closed and the picture seen: gyro.new grows, and is gyro.bin when done */
static void file(char *p, size_t n, const char *f) { const char *d = getenv("TG_DATA_DIR"); snprintf(p, n, "%s/%s", d ? d : ".", f); }
static int save_s(void) { const char *t = getenv("F4_SAVE_S"); return t ? atoi(t) : 90; }
static int saver(void) {
    char a[300], b[300]; file(a, sizeof a, "gyro.new"); file(b, sizeof b, "gyro.bin"); FILE *f = fopen(a, "we"); if (!f) return 1;
    struct timespec w; clock_gettime(CLOCK_REALTIME, &w); kept r = { us(), w.tv_sec * 1000000LL + w.tv_nsec / 1000, 0x4f525947, { 0 } }; fwrite(&r, sizeof r, 1, f);      /* the first record: "GYRO", our clock and the time of day at one moment */
    room = (unsigned)(save_s() + 5) * 1000; if (!(mem = malloc(room * sizeof *mem))) return 1;
    unsigned done = 0; int bad = 0; pthread_t t; if (pthread_create(&t, NULL, reader, NULL)) return 1;
    for (int i = save_s(); i--; ) { sleep(1); unsigned to = __atomic_load_n(&saved, __ATOMIC_ACQUIRE); bad |= fwrite(mem + done, sizeof *mem, to - done, f) != to - done; done = to; fflush(f); }
    bad |= fclose(f) != 0; bad = bad || rename(a, b); tgc_log(bad ? 'W' : 'I', "gyro_test", "saved %u values: %s", done, bad ? "failed" : "done"); return bad;
}
static void save(void) {
    pid_t p = fork(); if (p) { if (p > 0) waitpid(p, NULL, 0); return; }
    if (setsid() < 0 || fork()) _exit(0);
    for (int i = 3; i < 256; i++) close(i);
    execl("/proc/self/exe", "gyro_test", "save", (char *)NULL); _exit(1);
}
static int saving(void) { char a[300]; struct stat t; file(a, sizeof a, "gyro.new"); return stat(a, &t) || time(NULL) - t.st_mtime > 5 ? -1 : (int)(t.st_size / (long)sizeof(kept)) - 1; }      /* values so far; -1 = none runs */
int main(int c, char **v_) {
    if (c > 1 && !strcmp(v_[1], "save")) return saver();
    tg_ui *ui = tg_ui_open_popup("ramiss_au_comms"); if (!ui) return 1;
    tg_ui_load_palette(ui); pthread_t t; if (pthread_create(&t, NULL, reader, NULL)) return 1;
    int64_t logged = us(), was_at = logged; unsigned was = 0; int rate = 0; int64_t began = 0, counted = 0; int draw_ms = 0;
    for (;;) {
        /* the orientation at every drawing; the numbers about the delay twice a second, or nobody could read them */
        static int age[RING], took[RING], k; static char v[10][60]; int64_t top = us(); const int count = !k || top - counted >= 500000; if (count) counted = top;
        au_gyro g; float w[3]; pthread_mutex_lock(&mu); if (count) k = n < 1000 ? (int)n : 1000; if (count) for (int i = 0; i < k; i++) { age[i] = R[(n - 1 - i) % RING].age; took[i] = R[(n - 1 - i) % RING].took; }      /* the last 5 s */
        g = G; memcpy(w, turn, sizeof w); unsigned total = n; int64_t at = heard, now = us(); f4link_status l = L; pthread_mutex_unlock(&mu);
        if (now - was_at >= 1000000) { rate = (int)((total - was) * 1000000LL / (now - was_at)); was = total; was_at = now; }
        int live = at && now - at < 1000000; if (count) { qsort(age, (size_t)k, sizeof *age, up_to); qsort(took, (size_t)k, sizeof *took, up_to); } if (!live) memset(v, 0, sizeof v);
        const char *st = live ? "Live" : !__atomic_load_n(&linked, __ATOMIC_RELAXED) ? "AU Comms is not running" : !strcmp(l.why, "race") ? "Off in Race Mode" : !strcmp(l.why, "user") ? "Messages are off" : !strcmp(l.why, "silent") ? "No messages from air unit" : !strcmp(l.why, "wait") ? "Starting in Race Mode" : l.up != 1 ? "Air unit not connected" : "Waiting for the gyro";
        const char *tip = live ? NULL : !strcmp(l.why, "race") ? "Race Mode is on, so messages are off on purpose.\nTo change it: AU Comms,\nEnable during Race Mode" : !strcmp(l.why, "wait") ? "Race Mode is on, and you enabled messages.\nWaiting for the air unit. If this stays,\nturn Race Mode off once" : !strcmp(l.why, "user") ? "Off on purpose: allowable bandwidth is 0 %, or this page\nis switched off in the priority list" : !strcmp(l.why, "silent") ? "An air unit is connected, but sends no messages.\nIs free04 installed and switched on there?" : NULL;
        if (live && k && (count || !*v[0])) {
            snprintf(v[0], 60, "%d.%d ms", age[k / 2] / 1000, age[k / 2] % 1000 / 100); snprintf(v[1], 60, "%d.%d to %d.%d ms", age[0] / 1000, age[0] % 1000 / 100, age[k - 1] / 1000, age[k - 1] % 1000 / 100);
            snprintf(v[2], 60, "%d.%d ms", age[k * 99 / 100] / 1000, age[k * 99 / 100] % 1000 / 100); snprintf(v[3], 60, "+/- %d.%d ms", (int)g.live.clock_us / 1000, (int)g.live.clock_us % 1000 / 100);
            snprintf(v[4], 60, "%d a second, %d in each", rate, g.n); snprintf(v[5], 60, "%u", g.missed);
        }
        if (live && g.n) {
            const float *q = g.s[g.n - 1].q; snprintf(v[6], 60, "%.3f  %.3f  %.3f  %.3f", q[0], q[1], q[2], q[3]); snprintf(v[7], 60, "%.0f  %.0f  %.0f degrees/s", w[0] * 57.3f, w[1] * 57.3f, w[2] * 57.3f); snprintf(v[8], 60, "%u", g.frame);
        }
        static const char *const name[] = { "Reaches a mod after", "Fastest to slowest, last 5 s", "99 of 100 within", "Uncertainty of these times", "Messages", "Missing readings", "Orientation w x y z", "Turning", "Video frame" };
        tg_ui_item it[12]; char sn[60]; int z = 0; char tb[200], *ln; snprintf(tb, sizeof tb, "%s", tip ? tip : ""); if (tip) for (ln = strtok(tb, "\n"); ln; ln = strtok(NULL, "\n")) it[z++] = (tg_ui_item){ .kind = TG_ITEM_ROW, .label = ln }; else for (int i = 0; i < 9; i++) { it[z++] = (tg_ui_item){ .kind = TG_ITEM_ROW, .label = name[i], .value = *v[i] ? v[i] : "-" }; if (i == 5) it[z++] = (tg_ui_item){ .kind = TG_ITEM_ROW, .label = "Missing readings expected in low power state" }; }
        int sv = saving(); if (sv >= 0) began = 0;
        if (!tip || sv >= 0) { if (sv >= 0) snprintf(sn, sizeof sn, "%d values. Goes on when closed, max %d s", sv, save_s()); else if (began) snprintf(sn, sizeof sn, now - began > 4000000 ? "Could not write the file" : "Starting"); else snprintf(sn, sizeof sn, "OK to save the next %d s", save_s()); it[z++] = (tg_ui_item){ .kind = TG_ITEM_ROW, .label = sv >= 0 ? "Saving" : "Save to a file", .value = sn }; }
        static const tg_ui_tab tab = { .label = "Gyro" }; tg_ui_screen s = { .tabs = &tab, .ntabs = 1, .focus = 1, .dim_rail = 1, .head = { .title = "Cam Gyro Diag", .status = st }, .items = it, .n = z, .scroll = 1, .hint = tip || sv >= 0 ? "BACK  close" : "OK  save   ·   BACK  close" };
        tg_ui_pane(ui, &s); tg_ui_present(ui);
        if (live && k && count && now - logged >= 5000000) { logged = now; tgc_log('I', "gyro_test", "age at a mod, us: min %d median %d p99 %d max %d; of it until AU Comms: median %d p99 %d max %d; clock +-%u; %d/s, %d each, missing %u readings, lost on the radio %u messages, frame %u", age[0], age[k / 2], age[k * 99 / 100], age[k - 1], took[k / 2], took[k * 99 / 100], took[k - 1], g.live.clock_us, rate, g.n, g.missed, g.live.lost, g.frame); }
        draw_ms = (int)((us() - top) / 1000); int key = tg_ui_key(ui, draw_ms > 45 ? draw_ms : 50 - draw_ms > 20 ? 50 - draw_ms : 20);      /* up to 20 a second, and never busy for more than half of the time */ if (key == TG_UI_OK && !tip && sv < 0 && (!began || now - began > 4000000)) { began = now; save(); }
        if (key == TG_UI_BACK || key == TG_UI_EXIT) break;
    }
    tg_ui_close(ui); return 0;
}
