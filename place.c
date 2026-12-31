/* SPDX-License-Identifier: AGPL-3.0-or-later
 * Places the small card: shows it at the foot of the screen, where it will be, while left and right move it. A page of its
 * own because core.display shows no overlay card while the settings are open. A popup bar, so the picture stays live. */
#include "tgc.h"
#include "tg_ui.h"
#include "hud.h"
#include <unistd.h>
#define BAR_H 150
#define ID "ramiss_au_comms"
static hud_font small; static uint32_t card[HUD_W * HUD_H];
static uint8_t *load(size_t *len) {
    char p[400]; const char *t = getenv("AU_ASSETS"); if (t) snprintf(p, sizeof p, "%s/label.bmf", t); else snprintf(p, sizeof p, "%s/mods/" ID "/assets/label.bmf", tgc_current_dir());
    FILE *f = fopen(p, "rb"); if (!f) return NULL; uint8_t *b = malloc(1 << 18); *len = b ? fread(b, 1, 1 << 18, f) : 0; fclose(f); return b;
}
static int value(const char *key, int dflt) { char v[16]; return tgc_cfg_get(ID, key, v, sizeof v) > 0 ? atoi(v) : dflt; }
static void draw(tg_ui *ui, int at, const char *note) {
    uint32_t *px = tg_ui_pixels(ui); const int top = TG_UI_H - BAR_H;
    for (int y = top; y < TG_UI_H; y++) memset(px + y * TG_UI_W, 0, TG_UI_W * 4);
    const char *say = note ? note : "LEFT, RIGHT  move   ·   OK  save   ·   BACK  leave it as it was"; int w = tg_ui_text_width(ui, TG_FONT_SMALL, say), h = tg_ui_line_height(ui, TG_FONT_SMALL), x = (TG_UI_W - w) / 2, y = top + 14;
    tg_ui_rect(ui, x - 28, y - 10, w + 56, h + 20, tg_ui_corner(ui, 14), 0xe0101a1c); tg_ui_text(ui, TG_FONT_SMALL, x, y, say, 0xffe8f1f1);
    /* the card as link.c shows it, with made-up numbers. It comes premultiplied, the canvas wants it straight */
    const hud_colors c = { 0xb80b1315, 0xff24474a, 0xffe8f1f1, 0xffa3b5b7, 0xff5fd4c4, 0xffffb020, 0xffe5534b }; hud_in in = { .out = 14500, .lim = 36000 };
    hud_mini(card, &in, &c, &small); int cx = hud_mini_x(at, TG_UI_W), cy = TG_UI_H - HUD_MH - 4;
    for (int j = 0; j < HUD_MH; j++) for (int i = 0; i < HUD_MW; i++) { uint32_t p = card[j * HUD_W + i], a = p >> 24, o = a << 24; if (a) for (int k = 0; k < 24; k += 8) { uint32_t v = ((p >> k & 255) * 255 + a / 2) / a; o |= (v > 255 ? 255 : v) << k; } px[(cy + j) * TG_UI_W + cx + i] = o; }
    tg_ui_outline(ui, cx, cy, HUD_MW, HUD_MH, 10, 2, 0xff5fd4c4);
    tg_ui_present(ui);
}
int main(void) {
    size_t n = 0; uint8_t *f = load(&n); if (!f || hud_font_load(&small, f, n)) { tgc_log('W', "place_card", "font missing"); return 1; }
    tg_ui *ui = tg_ui_open_popup_at(ID, 0, TG_UI_H - BAR_H, TG_UI_W, BAR_H); if (!ui) return 1;
    tg_ui_key_sounds(ui); int at = value("small_x", 50); const char *note = NULL;
    for (;;) {
        draw(ui, at, note); int k = tg_ui_key(ui, 60000); note = NULL;      /* left alone for a minute: closes, nothing changed */
        if (k == TG_UI_LEFT) at = at > 0 ? at - 1 : 0; else if (k == TG_UI_RIGHT) at = at < 100 ? at + 1 : 100;
        else if (k == TG_UI_OK) {
            char v[8], bad[64]; int reload; snprintf(v, sizeof v, "%d", at); const char *key = "small_x", *val = v;
            if (!tgc_cfg_set(ID, 1, &key, &val, &reload, bad, sizeof bad)) break;
            note = "Not saved. Press OK to try again";
        } else if (k == TG_UI_BACK || k == TG_UI_EXIT || k == TG_UI_NONE) break;
    }
    tg_ui_close(ui); return 0;
}
