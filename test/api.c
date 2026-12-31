/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Mods talking through the whole chain, on both ends: api <socket on the goggles> <socket on the O4>
 * <folder with the user's choice> <file with the list> */
#include "../f4/f4link.h"
#include <time.h>
static int as(const char *name, const char *mod) { setenv("F4_LINK", name, 1); for (int i = 0; i < 100; i++) { int fd = f4link_open(mod); if (fd >= 0) return fd; usleep(100000); } return -1; }
static f4link_msg m; static double t(void) { struct timespec s; clock_gettime(CLOCK_MONOTONIC, &s); return s.tv_sec + s.tv_nsec / 1e9; }
/* waits for one kind of message, from `mod` if named: 1 got it */
static int want(int fd, int op, const char *mod, uint32_t id, const char *has, double s) {
    for (double end = t() + s; t() < end; ) { int r = f4link_recv(fd, &m, 200); if (r < 0) return -1; if (!r || m.op != op || (mod && !f4link_is(&m, mod))) continue; uint32_t i; memcpy(&i, m.id, 4); m.data[m.len < F4L_MAX ? m.len : F4L_MAX - 1] = 0; if (i == id && (!has || strstr((char *)m.data, has))) return 1; }
    return 0;
}
static int res(int fd, uint32_t id, double s) { return want(fd, F4L_RESULT, NULL, id, NULL, s) == 1 ? m.data[0] : -1; }
static int state(int fd, const char *has, double s) { return want(fd, F4L_MSG, "link", 0, has, s) == 1; }
static int bad; static void is(int ok, const char *what) { printf("%s mod interface: %s\n", ok ? "ok  " : "FAIL", what); fflush(stdout); bad |= !ok; }
static void store(const char *dir, const char *file, const char *text) { char p[300], q[310]; snprintf(p, sizeof p, "%s/%s", dir, file); snprintf(q, sizeof q, "%s.n", p); FILE *f = fopen(q, "w"); if (f) { fputs(text, f); fclose(f); rename(q, p); } }
int main(int c, char **v) {
    if (c < 5) return 2;
    int g = as(v[1], "example"), g2 = as(v[1], "bystander"), o = as(v[2], "example"); static uint8_t big[4000]; if (g < 0 || g2 < 0 || o < 0) { puts("FAIL mod interface: cannot connect"); return 1; }
    for (int i = 0; i < (int)sizeof big; i++) big[i] = (uint8_t)(i * 7 + i / 256);
    f4link_listen(g, "link"); is(state(g, "up=1", 15), "link state with up=1");
    f4link_send(g, 200, 77, big, sizeof big);
    is(want(o, F4L_MSG, "example", 0, NULL, 20) == 1 && m.topic == 200 && m.len == (int)sizeof big && !memcmp(m.data, big, sizeof big), "goggles to O4, 4000 bytes, unchanged, with its topic");
    is(res(g, 77, 20) == 1, "result: arrived");
    big[0] = 9; f4link_need(o, 5000); f4link_send(o, 0, 5, big, sizeof big);
    is(want(g, F4L_MSG, "example", 0, NULL, 20) == 1 && m.topic == 0 && m.len == (int)sizeof big && !memcmp(m.data, big, sizeof big), "O4 to goggles, 4000 bytes, unchanged");
    f4link_send_to(g, "link", 0, 78, "share=25", 8); is(res(g, 78, 5) == 0, "nobody can speak as the link itself");
    is(f4link_recv(g2, &m, 0) == 0, "a mod with another name hears nothing");
    f4link_listen(g2, "au_stats"); f4link_send_to(g2, "au_stats", 0, 60, "{\"every\":400,\"for\":3}", 21); is(want(g2, F4L_MSG, "au_stats", 0, "mem=", 10) == 1, "a mod reads another mod's data by its name");
    int many[50], all = 1; for (int i = 0; i < 50; i++) { char n[16]; snprintf(n, sizeof n, "many%d", i); all &= (many[i] = as(v[1], n)) >= 0; f4link_listen(many[i], "link"); }
    for (int i = 0; i < 50; i++) all &= state(many[i], "mode=0", 3);
    is(all, "50 more mods at once"); for (int i = 0; i < 50; i++) close(many[i]);
    int x = as(v[1], "other"), xo = as(v[2], "other"); f4link_listen(x, "link"); f4link_listen(xo, "link");
    for (int i = 0; i < 5; i++) f4link_send(x, 22, 90 + i, big, sizeof big);
    is(res(x, 94, 5) == 0, "one mod cannot fill the queue: its fifth message is refused"); is(res(x, 93, 30) == 1, "the others of it arrive");
    /* the limit of this test is 1 % = 12.6 KB/s */
    f4link_need(o, 9000); usleep(100000); f4link_need(xo, 8000); is(state(xo, "mode=4", 5), "no room: told so"); f4link_send(xo, 0, 70, "x", 1); is(res(xo, 70, 3) == 0, "no room: refused");
    store(v[3], "mods_top", "other,example"); is(state(xo, "mode=0", 8), "first in the user's order: has room"); f4link_send(xo, 0, 71, "x", 1); is(res(xo, 71, 10) == 1, "and sends"); f4link_send(o, 0, 72, "x", 1); is(res(o, 72, 3) == 0, "the one behind it waits now");
    f4link_need(xo, 0); f4link_need(o, 0); usleep(300000); int ok = 0; for (int i = 0; i < 40; i++) { f4link_send(xo, 0, 100 + i, big, 1000); ok += res(xo, 100 + i, 5) == 1; } is(ok > 0 && ok < 12, "a mod that named no need cannot send much"); printf("     %d of 40\n", ok);
    store(v[3], "mods_off", "other,gone"); is(state(x, "mode=3", 5) && state(xo, "mode=3", 5), "switched off: told so at both ends");
    f4link_send(x, 22, 85, "x", 1); f4link_send(xo, 22, 86, "x", 1); is(res(x, 85, 3) == 0 && res(xo, 86, 3) == 0, "switched off: refused at both ends");
    f4link_send(g, 20, 87, "still", 5); is(res(g, 87, 10) == 1, "the other mods go on");
    sleep(6); char l[4000] = ""; FILE *f = fopen(v[4], "r"); if (f) { l[fread(l, 1, sizeof l - 1, f)] = 0; fclose(f); } printf("%s", l);
    is(strstr(l, "\nother\t") && strstr(l, "\nexample\t") && strstr(l, "\nrecname\t-1 ") && strstr(l, "\nau_stats\t-1 "), "the list names the mods of both ends");
    store(v[3], "mods_off", ""); is(state(x, "mode=0", 5) && state(xo, "mode=0", 5), "switched on again"); close(x); close(xo);
    close(g2); is(state(g, "up=0", 80), "told when the air unit falls silent");
    f4link_send(g, 20, 79, "x", 1); is(res(g, 79, 2) == 0, "refused at once without an air unit");
    is(state(g, "up=1", 15), "told when it is back");
    f4link_send(g, 20, 80, "again", 5); is(res(g, 80, 20) == 1, "works again");
    return bad;
}
