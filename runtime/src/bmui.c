/* SPDX-License-Identifier: MIT */
/*
 * bmui.c — bare-metal UI primitives for the ghidora boot menu.
 *
 * Everything draws into the fb back buffer (fb.ptr): 32-bit pixels,
 * fb.stride pixels per row. Integer math only.
 */

#include "bmui.h"
#include "fb.h"
#include "string.h"

/* Font access: the bitmap lives in fb.c's console state. */
void fb_font_info(u8 **ptr, u32 *width, u32 *height);

/* ---- low level ---- */

static inline void put_px(int x, int y, u32 rgb)
{
    if (x < 0 || y < 0 || x >= (int)fb.width || y >= (int)fb.height)
        return;
    rgb_t c = {(u8)(rgb >> 16), (u8)(rgb >> 8), (u8)rgb};
    fb.ptr[y * fb.stride + x] = fb_rgb2pixel(c);
}

/* alpha blend src over the existing pixel: a in 0..255 */
static inline void blend_px(int x, int y, u32 rgb, u32 a)
{
    if (x < 0 || y < 0 || x >= (int)fb.width || y >= (int)fb.height)
        return;
    if (a >= 255) {
        put_px(x, y, rgb);
        return;
    }
    rgb_t d = fb_pixel2rgb(fb.ptr[y * fb.stride + x]);
    u32 inv = 255 - a;
    rgb_t out;
    out.r = (u8)((((rgb >> 16) & 0xff) * a + d.r * inv) / 255);
    out.g = (u8)((((rgb >> 8) & 0xff) * a + d.g * inv) / 255);
    out.b = (u8)(((rgb & 0xff) * a + d.b * inv) / 255);
    fb.ptr[y * fb.stride + x] = fb_rgb2pixel(out);
}

/* ---- shapes ---- */

void bmui_fill(int x, int y, int w, int h, u32 rgb)
{
    /* clip once, then write rows directly */
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > (int)fb.width) w = (int)fb.width - x;
    if (y + h > (int)fb.height) h = (int)fb.height - y;
    if (w <= 0 || h <= 0)
        return;
    rgb_t rc = {(u8)(rgb >> 16), (u8)(rgb >> 8), (u8)rgb};
    u32 px = fb_rgb2pixel(rc);
    for (int row = y; row < y + h; row++) {
        u32 *p = fb.ptr + row * fb.stride + x;
        for (int col = 0; col < w; col++)
            p[col] = px;
    }
}

void bmui_vgrad(int x, int y, int w, int h, u32 rgb_top, u32 rgb_bot)
{
    if (h <= 1)
        h = 2;
    for (int row = 0; row < h; row++) {
        u32 t = (u32)row * 255 / (u32)(h - 1);
        u32 inv = 255 - t;
        u32 r = (((rgb_top >> 16) & 0xff) * inv + ((rgb_bot >> 16) & 0xff) * t) / 255;
        u32 g = (((rgb_top >> 8) & 0xff) * inv + ((rgb_bot >> 8) & 0xff) * t) / 255;
        u32 b = ((rgb_top & 0xff) * inv + (rgb_bot & 0xff) * t) / 255;
        u32 rgb = (r << 16) | (g << 8) | b;
        for (int col = x; col < x + w; col++)
            put_px(col, y + row, rgb);
    }
}

/* Corner inset for one scanline: for a corner radius r, at `edge` pixels
 * from the rect edge (0 = first row of the corner band), how far the arc
 * insets horizontally. Integer circle solve. */
static int corner_inset(int r, int edge)
{
    if (edge >= r)
        return 0;
    int ry = r - edge;
    int best = 0;
    for (int dx = 0; dx <= r; dx++) {
        int rx = r - dx;
        if (rx * rx + ry * ry <= r * r)
            best = dx;
        else
            break;
    }
    return r - best;
}

/* Inset of the rounded-rect span at scanline `row` of an h-tall rect. */
static int row_inset(int r, int row, int h)
{
    if (r <= 0)
        return 0;
    if (row < r)
        return corner_inset(r, row);
    if (row >= h - r)
        return corner_inset(r, h - 1 - row);
    return 0;
}

static int clamp_r(int r, int w, int h)
{
    if (r > w / 2)
        r = w / 2;
    if (r > h / 2)
        r = h / 2;
    return r < 0 ? 0 : r;
}

void bmui_rrect_fill(int x, int y, int w, int h, int r, u32 rgb)
{
    r = clamp_r(r, w, h);
    for (int row = 0; row < h; row++) {
        int in = row_inset(r, row, h);
        bmui_fill(x + in, y + row, w - 2 * in, 1, rgb);
    }
}

void bmui_rrect_vgrad(int x, int y, int w, int h, int r, u32 rgb_top, u32 rgb_bot)
{
    r = clamp_r(r, w, h);
    if (h <= 1)
        h = 2;
    for (int row = 0; row < h; row++) {
        u32 t = (u32)row * 255 / (u32)(h - 1);
        u32 inv = 255 - t;
        u32 cr = (((rgb_top >> 16) & 0xff) * inv + ((rgb_bot >> 16) & 0xff) * t) / 255;
        u32 cg = (((rgb_top >> 8) & 0xff) * inv + ((rgb_bot >> 8) & 0xff) * t) / 255;
        u32 cb = ((rgb_top & 0xff) * inv + (rgb_bot & 0xff) * t) / 255;
        u32 rgb = (cr << 16) | (cg << 8) | cb;
        int in = row_inset(r, row, h);
        bmui_fill(x + in, y + row, w - 2 * in, 1, rgb);
    }
}

/* Ring outline: per scanline, fill between the outer span and the inner
 * span (inset by thick). Corners stay concentric by shrinking the inner
 * radius. */
void bmui_rrect_outline(int x, int y, int w, int h, int r, int thick, u32 rgb)
{
    r = clamp_r(r, w, h);
    int ri = r - thick;
    if (ri < 0)
        ri = 0;
    for (int row = 0; row < h; row++) {
        int oi = row_inset(r, row, h);
        int ii;
        if (row < thick || row >= h - thick)
            ii = oi; /* top/bottom bands: fill the whole outer span width */
        else
            ii = row_inset(ri, row - thick, h - 2 * thick) + thick;
        if (ii < oi)
            ii = oi;
        /* left ring segment + right ring segment; full width on edge bands */
        if (row < thick || row >= h - thick) {
            bmui_fill(x + oi, y + row, w - 2 * oi, 1, rgb);
        } else {
            bmui_fill(x + oi, y + row, ii - oi, 1, rgb);
            bmui_fill(x + w - ii, y + row, ii - oi, 1, rgb);
        }
    }
}

void bmui_circle_fill(int cx, int cy, int r, u32 rgb)
{
    for (int dy = -r; dy <= r; dy++) {
        int half = 0;
        for (int dx = r; dx >= 0; dx--) {
            if (dx * dx + dy * dy <= r * r) {
                half = dx;
                break;
            }
        }
        bmui_fill(cx - half, cy + dy, 2 * half + 1, 1, rgb);
    }
}

void bmui_line(int x0, int y0, int x1, int y1, int thick, u32 rgb)
{
    int dx = x1 - x0, dy = y1 - y0;
    int steps = (dx > 0 ? dx : -dx) > (dy > 0 ? dy : -dy) ? (dx > 0 ? dx : -dx) : (dy > 0 ? dy : -dy);
    if (steps == 0) {
        bmui_circle_fill(x0, y0, thick / 2 + 1, rgb);
        return;
    }
    for (int i = 0; i <= steps; i++) {
        int x = x0 + dx * i / steps;
        int y = y0 + dy * i / steps;
        bmui_circle_fill(x, y, thick / 2 + 1, rgb);
    }
}

/* ---- text ---- */

static u8 *font_ptr;
static u32 font_w, font_h;
static bool font_ready;

static void font_ensure(void)
{
    if (!font_ready) {
        fb_font_info(&font_ptr, &font_w, &font_h);
        font_ready = font_ptr != NULL;
    }
}

int bmui_font_height(int scale)
{
    font_ensure();
    return (int)font_h * (scale < 1 ? 1 : scale);
}

int bmui_text_width(int scale, const char *s)
{
    font_ensure();
    if (!font_ready || !s)
        return 0;
    if (scale < 1)
        scale = 1;
    return (int)strlen(s) * (int)font_w * scale;
}

int bmui_text(int x, int y, u32 rgb, int scale, const char *s)
{
    font_ensure();
    if (!font_ready || !s)
        return 0;
    if (scale < 1)
        scale = 1;

    int cx = x;
    for (const char *p = s; *p; p++) {
        u8 c = (u8)*p;
        if (c < 0x20 || c >= 0x20 + 96)
            c = '?';
        c -= 0x20;
        for (u32 gy = 0; gy < font_h; gy++)
            for (u32 gx = 0; gx < font_w; gx++) {
                u8 v = font_ptr[c * font_w * font_h + gy * font_w + gx];
                if (!v)
                    continue;
                for (int sy = 0; sy < scale; sy++)
                    for (int sx = 0; sx < scale; sx++)
                        blend_px(cx + (int)gx * scale + sx, y + (int)gy * scale + sy, rgb, v);
            }
        cx += (int)font_w * scale;
    }
    return cx - x;
}

void bmui_text_center(int cx, int y, u32 rgb, int scale, const char *s)
{
    int w = bmui_text_width(scale, s);
    bmui_text(cx - w / 2, y, rgb, scale, s);
}

/* ---- icons ---- */

void bmui_icon(bmui_icon_t kind, int x, int y, int size, u32 rgb)
{
    int cx = x + size / 2, cy = y + size / 2;
    int u = size / 16; /* unit scale */
    if (u < 1)
        u = 1;

    switch (kind) {
    case BMUI_ICON_ANDROID: {
        /* robot head: dome + antennae + eyes */
        int r = size * 5 / 16;
        for (int dy = -r; dy <= 0; dy++) {
            int half = 0;
            for (int dx = r; dx >= 0; dx--)
                if (dx * dx + dy * dy <= r * r) {
                    half = dx;
                    break;
                }
            bmui_fill(cx - half, cy + dy, 2 * half + 1, 1, rgb);
        }
        bmui_fill(cx - r, cy, 2 * r, r / 3, rgb);
        /* antennae */
        bmui_line(cx - r / 2, cy - r + u, cx - r / 2 - 2 * u, cy - r - 3 * u, u, rgb);
        bmui_line(cx + r / 2, cy - r + u, cx + r / 2 + 2 * u, cy - r - 3 * u, u, rgb);
        /* eyes: punch holes with background — caller draws on tile, use dark */
        bmui_circle_fill(cx - r / 2, cy - r / 3, u + 1, 0x14171b);
        bmui_circle_fill(cx + r / 2, cy - r / 3, u + 1, 0x14171b);
        break;
    }
    case BMUI_ICON_GEAR: {
        int r = size / 4;
        bmui_circle_fill(cx, cy, r, rgb);
        for (int i = 0; i < 8; i++) {
            /* teeth at 8 compass positions */
            static const s8 off[8][2] = {{0, -1}, {1, -1}, {1, 0}, {1, 1},
                                         {0, 1},  {-1, 1}, {-1, 0}, {-1, -1}};
            int tx = cx + off[i][0] * (r + u) - u;
            int ty = cy + off[i][1] * (r + u) - u;
            bmui_fill(tx, ty, 2 * u + 2, 2 * u + 2, rgb);
        }
        bmui_circle_fill(cx, cy, r / 2, 0x14171b);
        break;
    }
    case BMUI_ICON_PULSE: {
        /* heartbeat / diagnostic waveform */
        int x0 = x + u, x1 = x + size - u;
        int mid = cy;
        bmui_line(x0, mid, x0 + (x1 - x0) / 4, mid, u, rgb);
        bmui_line(x0 + (x1 - x0) / 4, mid, x0 + (x1 - x0) * 3 / 8, mid - size / 4, u, rgb);
        bmui_line(x0 + (x1 - x0) * 3 / 8, mid - size / 4, x0 + (x1 - x0) / 2, mid + size / 4, u,
                  rgb);
        bmui_line(x0 + (x1 - x0) / 2, mid + size / 4, x0 + (x1 - x0) * 5 / 8, mid, u, rgb);
        bmui_line(x0 + (x1 - x0) * 5 / 8, mid, x1, mid, u, rgb);
        break;
    }
    case BMUI_ICON_TERMINAL: {
        /* >_ glyph */
        int x0 = x + size / 4, y0 = y + size / 4;
        bmui_line(x0, y0, x0 + 2 * u, y0 + 2 * u, u + 1, rgb);
        bmui_line(x0 + 2 * u, y0 + 2 * u, x0, y0 + 4 * u, u + 1, rgb);
        bmui_fill(x0 + u, y0 + 5 * u, 4 * u, u + 1, rgb);
        break;
    }
    case BMUI_ICON_WINDOWS: {
        int half = size / 4 - u;
        int gap = u + 1;
        bmui_fill(cx - half - gap / 2, cy - half - gap / 2, half, half, rgb);
        bmui_fill(cx + gap / 2, cy - half - gap / 2, half, half, rgb);
        bmui_fill(cx - half - gap / 2, cy + gap / 2, half, half, rgb);
        bmui_fill(cx + gap / 2, cy + gap / 2, half, half, rgb);
        break;
    }
    }
}

void bmui_keycap(int x, int y, const char *label, u32 rgb)
{
    int tw = bmui_text_width(1, label);
    int w = tw + 24, h = bmui_font_height(1) + 12;
    bmui_rrect_fill(x, y, w, h, 8, BMUI_SURF3);
    bmui_rrect_outline(x, y, w, h, 8, 1, BMUI_BORDER_HI);
    bmui_text(x + 12, y + 6, rgb, 1, label);
}
