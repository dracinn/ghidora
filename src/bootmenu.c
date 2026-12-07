/* SPDX-License-Identifier: MIT */
#include "bootmenu.h"
#include "fb.h"
#include "stdio.h"
#include "string.h"

/* j313 panel: 2560x1664. Geometry scaled from the OpenBoot reference UI
 * (designed at 3456x2234); device-specific values live here, not in drawing code. */
#define BM_MARGIN_X 160
#define BM_MARGIN_Y 120
#define BM_TILE_W 480
#define BM_TILE_H 320
#define BM_TILE_GAP 48

static const struct {
    const char *title;
    const char *subtitle;
    rgb_t accent;
} bm_entries[BOOTMENU_ENTRY_COUNT] = {
    [BOOTMENU_ENTRY_ANDROID] = {"Evolution X", "Android", {0x33, 0xcc, 0xff}},
    [BOOTMENU_ENTRY_RECOVERY] = {"OrangeFox", "Recovery", {0xff, 0x88, 0x22}},
    [BOOTMENU_ENTRY_LINUX] = {"Linux", "not installed", {0xcc, 0xcc, 0xcc}},
    [BOOTMENU_ENTRY_WINDOWS] = {"Windows", "not installed", {0x66, 0x99, 0xff}},
};

bootmenu_entry_t bootmenu_run(void)
{
    /* Dark backdrop, then one tile per entry in a horizontal row. */
    rgb_t bg = {0x10, 0x10, 0x14};
    fb_clear(bg);

    for (int i = 0; i < BOOTMENU_ENTRY_COUNT; i++) {
        u32 x = BM_MARGIN_X + i * (BM_TILE_W + BM_TILE_GAP);
        u32 y = BM_MARGIN_Y;
        rgb_t tile = {0x20, 0x20, 0x28};
        fb_fill(x, y, BM_TILE_W, BM_TILE_H, tile);
        /* accent bar: the per-entry identity colour, OpenBoot-style */
        fb_fill(x, y, BM_TILE_W, 8, bm_entries[i].accent);
    }
    fb_update();

    /* Text rendering uses the fb console once input+layout land; the tiles alone
     * are the first hardware proof. Default boot stays Android. */
    printf("bootmenu: rendered %d entries, default Android\n", BOOTMENU_ENTRY_COUNT);
    return BOOTMENU_ENTRY_ANDROID;
}
