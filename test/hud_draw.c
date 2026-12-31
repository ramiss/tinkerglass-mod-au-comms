/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Draws the card on a PC: hud_draw <assets> <out.ppm> [idle]. Build with -fsanitize=address. */
#include "../hud.h"
static uint8_t *rd(const char *d, const char *n, size_t *l) { char p[300]; snprintf(p, sizeof p, "%s/%s", d, n); FILE *f = fopen(p, "rb"); if (!f) exit(1); uint8_t *b = malloc(1 << 20); *l = fread(b, 1, 1 << 20, f); fclose(f); return b; }
int main(int c, char **v) {
    size_t a, b; uint8_t *fa = rd(v[1], "body.bmf", &a), *fb = rd(v[1], "label.bmf", &b); hud_font big, small; if (hud_font_load(&big, fa, a) || hud_font_load(&small, fb, b) || !hud_font_load(&(hud_font){ 0 }, fa, 5000)) return 2;
    hud_colors k = { 0xb80b1315, 0xff24474a, 0xffe8f1f1, 0xffa3b5b7, 0xff5fd4c4, 0xffffb020, 0xffe5534b };
    hud_in in = { .model = 5305, .gyro = 2, .gyro_chip = "ICM-40609-D", .cpu = 37, .temp = -99, .mem = { 168, 532 }, .data = { 55, 57 }, .rec = { 4120, 4248 }, .rtt = 21, .rmin = 8, .rmax = 34, .out = 3650, .cap = 9400, .back = 420, .lim = 36000, .share = 3, .low = 1, .limits = "Fastest: 1600+ kbps out, 488 back", .rate10 = 40, .recording = 1, .file = "DJI_001/DJI_20261230145946_0002_D.MP4", .n = HUD_HIST };
    for (int i = 0; i < HUD_HIST; i++) { in.h_cpu[i] = 38 + 14 * sin(i / 5.) + rand() % 9; in.h_rtt[i] = 18 + rand() % 9 + (i == 41 ? 34 : 0); in.h_out[i] = 3300 + rand() % 700; in.h_cap[i] = 9000 + rand() % 1100; }
    hud_in t = { .n = 0 }; hud_parse(&t, "up=9,cpu=5,f4cpu=0,mem=168/532,f4mem=8084,f4data=820,data=55/57,reclast=41/4248,recage=3");
    if (t.cpu != 5 || t.temp != -99 || t.mem[0] != 168 || t.data[1] != 57 || t.rec[1] != 4248 || t.model || t.gyro) return 3;
    hud_parse(&t, "x,,=,mem=1,temp=44,gyro=2,gyro_chip=ICM-40609-D,model=5305"); if (t.mem[0] != 168 || t.temp != 44 || t.model != 5305 || t.gyro != 2 || strcmp(t.gyro_chip, "ICM-40609-D")) return 4;
    for (int i = 0; i < 200; i++) { t.cpu = i; t.rtt = i * 9; hud_push(&t); } if (t.n != HUD_HIST || t.h_cpu[HUD_HIST - 1] != 100 || t.h_rtt[HUD_HIST - 1] != 999) return 5;
    if (c > 3 && !strcmp(v[3], "need")) { in.need = 2; in.share = 1; in.lim = 12000; in.need_bps = 14000; strcpy(in.by, "Camera gyro"); } else if (c > 3 && !strcmp(v[3], "weak")) { in.mode = 2; in.lim = 8000; in.cap = 2100; } else if (c > 3 && !strcmp(v[3], "calm")) { in.limits[0] = 0; in.used = 41; in.used_bps = 14700; in.room_bps = 36000; } else if (c > 3 && !strcmp(v[3], "used")) { in.limits[0] = 0; in.used = 100; in.used_bps = 398000; in.room_bps = 400000; in.out = 398000; in.lim = 400000; in.cap = 125300; in.low = 0; } else if (c > 3) { in = (hud_in){ .cpu = -1, .temp = -99, .rtt = -1, .rmax = -1, .out = -1, .cap = -1 }; }
    hud_parse(&t, "chip=46,lowpower=1,motor=0"); if (!t.low) return 10; hud_parse(&t, "chip=46,lowpower=0,motor=0"); if (t.low) return 10; hud_parse(&t, "lowpower=1"); hud_parse(&t, "chip=46"); if (t.low) return 10;
    char l[64]; if (hud_speed(l, sizeof l, "step=11/17,g=o,size=1000,aim=100,sent=200,kbs=99,rtt=123,p95=180,max=300,lost=0,late=4,latest=90,ok=1") != 1 || strcmp(l, "Test 11/17: 792 kbps out, 12 ms")) return 6;
    if (hud_speed(l, sizeof l, "done=1,out=199,top=1,back=61,many=1000,quick=92,stopped=0") || strcmp(l, "Fastest: 1592+ kbps out, 488 back") || hud_speed(l, sizeof l, "x") != -1) return 7;
    char w[40]; kbps_of(w, sizeof w, 14500, 36000); if (strcmp(w, "116 / 288 kbps")) return 8; kbps_of(w, sizeof w, 40, 36000); if (strcmp(w, "<1 / 288 kbps")) return 8; kbps_of(w, sizeof w, 400000, 1575000); if (strcmp(w, "3.2 / 12.6 Mbps")) return 8;
    if (hud_width(&small, "9999 / 9999 kbps") > HUD_MW - 12 || hud_width(&small, "Bandwidth allotment will increase") > HUD_W - 48) return 9;
    uint32_t *p = calloc(HUD_W * HUD_H, 4); if (c > 3 && !strncmp(v[3], "mini", 4)) { if (!strcmp(v[3], "mini2")) { in.out = 409500; in.lim = 1249000; } in.limits[0] = 0; hud_mini(p, &in, &k, &small); } else hud_draw(p, &in, &k, &big, &small);
    FILE *f = fopen(v[2], "wb"); fprintf(f, "P6 %d %d 255\n", HUD_W, HUD_H);
    for (int y = 0; y < HUD_H; y++) for (int x = 0; x < HUD_W; x++) { uint32_t bg = 0xff000000u | (0x40 + y / 6) << 16 | (0x68 + y / 6) << 8 | (0x90 - y / 6), q = hud_over(bg, p[y * HUD_W + x]); fputc(q >> 16, f); fputc(q >> 8, f); fputc(q, f); }
    fclose(f); free(p); free(fa); free(fb); return 0;
}
