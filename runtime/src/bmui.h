/* SPDX-License-Identifier: MIT */
/*
 * bmui.h — bare-metal UI primitives for the ghidora boot menu.
 *
 * Immediate-mode drawing into the fb back buffer; callers push the result
 * with fb_update()/fb_update_rows(). No floating point, no allocation:
 * everything is scanline integer math over the 32-bit framebuffer.
 */
#ifndef BMUI_H
#define BMUI_H

#include "types.h"

/* Theme (OpenBoot-inspired: graphite, silver text, amber accent) */
#define BMUI_BG_TOP     0x14171b
#define BMUI_BG_BOT     0x0c0e11
#define BMUI_SURF       0x1b1f25
#define BMUI_SURF2      0x212630
#define BMUI_SURF3      0x2b3038
#define BMUI_BORDER     0x363c46
#define BMUI_BORDER_HI  0x4f5764
#define BMUI_FG         0xf2f4f7
#define BMUI_FG2        0xd3d8e0
#define BMUI_MUTED      0x9aa3af
#define BMUI_DIM        0x858c97
#define BMUI_BRAND      0xffb000
#define BMUI_ACCENT     0xc9953a
#define BMUI_ACCENT_HI  0xd9a84e
#define BMUI_TILE_TOP   0x2f343c
#define BMUI_TILE_BOT   0x1c2026

void bmui_fill(int x, int y, int w, int h, u32 rgb);
void bmui_vgrad(int x, int y, int w, int h, u32 rgb_top, u32 rgb_bot);
void bmui_rrect_fill(int x, int y, int w, int h, int r, u32 rgb);
void bmui_rrect_vgrad(int x, int y, int w, int h, int r, u32 rgb_top, u32 rgb_bot);
void bmui_rrect_outline(int x, int y, int w, int h, int r, int thick, u32 rgb);
void bmui_circle_fill(int cx, int cy, int r, u32 rgb);
void bmui_line(int x0, int y0, int x1, int y1, int thick, u32 rgb);

/* Text using the built-in console font, tinted per-pixel over existing
 * content (the font bitmap is a grayscale intensity map). scale >= 1 is
 * integer nearest-neighbour upscaling. Returns the drawn width in px. */
int bmui_text(int x, int y, u32 rgb, int scale, const char *s);
int bmui_text_width(int scale, const char *s);
void bmui_text_center(int cx, int y, u32 rgb, int scale, const char *s);
int bmui_font_height(int scale);

/* Icon glyphs, drawn procedurally into a size x size box at (x, y). */
typedef enum {
    BMUI_ICON_ANDROID = 0,
    BMUI_ICON_GEAR,
    BMUI_ICON_PULSE,
    BMUI_ICON_TERMINAL,
    BMUI_ICON_WINDOWS,
} bmui_icon_t;

void bmui_icon(bmui_icon_t kind, int x, int y, int size, u32 rgb);

/* Keycap: small rounded key hint with a glyph label. */
void bmui_keycap(int x, int y, const char *label, u32 rgb);

#endif
