/* SPDX-License-Identifier: MIT */
/*
 * bootmenu.c — ghidora boot picker, OpenBoot-inspired tile interface.
 *
 * Layout adapts to the framebuffer through a per-mille scale factor
 * (designed at 2560 px wide). Rendering is immediate-mode into the fb
 * back buffer with full repaint on state change; the pointer cursor is
 * composited with a saved underlay so motion only touches its own rows.
 */

#include "bootmenu.h"
#include "bmui.h"
#include "fb.h"
#include "iodev.h"
#include "string.h"
#include "utils.h"

/* ---- entries ---- */

static const bootmenu_entry_desc_t bm_entries[BOOTMENU_ENTRY_COUNT] = {
    [BOOTMENU_ENTRY_ANDROID] = {
        .id = "android",
        .title = "Evolution X",
        .subtitle = "Android 17",
        .enabled = true,
        .icon = BM_ICON_ANDROID,
        .accent_r = 0x3d, .accent_g = 0xdc, .accent_b = 0x84,
        .detail_loader = "evox/Image + j313.dtb",
        .detail_initramfs = "evox/initramfs-android.img",
        .detail_notes = "nvme0n1p9 system / p11 vendor",
    },
    [BOOTMENU_ENTRY_ANDROID_RECOVERY] = {
        .id = "android-recovery",
        .title = "OrangeFox",
        .subtitle = "Recovery",
        .enabled = true,
        .icon = BM_ICON_GEAR,
        .accent_r = 0xff, .accent_g = 0x88, .accent_b = 0x22,
        .detail_loader = "evox/Image + j313.dtb",
        .detail_initramfs = "evox/initramfs-android.img",
        .detail_notes = "androidboot.mode=recovery",
    },
    [BOOTMENU_ENTRY_ANDROID_SMOKE] = {
        .id = "android-smoke",
        .title = "Smoke Test",
        .subtitle = "Diagnostic",
        .enabled = true,
        .icon = BM_ICON_PULSE,
        .accent_r = 0x44, .accent_g = 0xdd, .accent_b = 0x66,
        .detail_loader = "evox/Image + j313.dtb",
        .detail_initramfs = "evox/initramfs-android.img",
        .detail_notes = "ramdisk smoke test + kmsg log",
    },
    [BOOTMENU_ENTRY_LINUX] = {
        .id = "linux",
        .title = "Linux",
        .subtitle = "Not installed",
        .enabled = false,
        .icon = BM_ICON_TERMINAL,
        .accent_r = 0xcc, .accent_g = 0xcc, .accent_b = 0xcc,
        .detail_loader = "-",
        .detail_initramfs = "-",
        .detail_notes = "reserved",
    },
    [BOOTMENU_ENTRY_WINDOWS] = {
        .id = "windows",
        .title = "Windows",
        .subtitle = "Reserved",
        .enabled = false,
        .icon = BM_ICON_WINDOWS,
        .accent_r = 0x66, .accent_g = 0x99, .accent_b = 0xff,
        .detail_loader = "-",
        .detail_initramfs = "-",
        .detail_notes = "reserved",
    },
};

/* ---- input plumbing ---- */

__attribute__((weak)) bootmenu_key_t bootmenu_hid_poll_key(void)
{
    return BM_KEY_NONE;
}

__attribute__((weak)) bool bootmenu_hid_poll_pointer(bootmenu_pointer_t *out)
{
    (void)out;
    return false;
}

static bootmenu_key_t poll_console_iodevs(void)
{
    static int esc_state = 0;
    static const iodev_id_t console_devs[] = {
        IODEV_UART,
        IODEV_DOCKCHANNEL_UART,
        IODEV_USB_VUART,
        IODEV_USB0,
    };

    for (size_t i = 0; i < sizeof(console_devs) / sizeof(console_devs[0]); i++) {
        iodev_id_t id = console_devs[i];
        if (!(iodev_get_usage(id) & USAGE_CONSOLE))
            continue;
        iodev_handle_events(id);
        if (iodev_can_read(id) <= 0)
            continue;

        u8 ch = 0;
        if (iodev_read(id, &ch, 1) != 1)
            continue;

        if (esc_state == 0 && ch == 0x1b) {
            esc_state = 1;
            continue;
        }
        if (esc_state == 1) {
            esc_state = (ch == '[') ? 2 : 0;
            continue;
        }
        if (esc_state == 2) {
            esc_state = 0;
            if (ch == 'D')
                return BM_KEY_LEFT;
            if (ch == 'C')
                return BM_KEY_RIGHT;
            if (ch == 'A')
                return BM_KEY_UP;
            if (ch == 'B')
                return BM_KEY_DOWN;
            continue;
        }

        switch (ch) {
            case '\t':
                return BM_KEY_TAB;
            case '\r':
            case '\n':
            case ' ':
                return BM_KEY_ENTER;
            case 'a':
            case 'A':
            case 'h':
            case 'H':
                return BM_KEY_LEFT;
            case 'd':
            case 'D':
            case 'l':
            case 'L':
                return BM_KEY_RIGHT;
            case '1':
                return BM_KEY_1;
            case '2':
                return BM_KEY_2;
            case '3':
                return BM_KEY_3;
            case '4':
                return BM_KEY_4;
            case '5':
                return BM_KEY_5;
            default:
                break;
        }
    }
    return BM_KEY_NONE;
}

bootmenu_key_t bootmenu_poll_key(void)
{
    bootmenu_key_t k = bootmenu_hid_poll_key();
    if (k != BM_KEY_NONE)
        return k;
    return poll_console_iodevs();
}

/* ---- layout ---- */

static u32 sc_mille; /* per-mille of the 2560 px design width */
static int S(int v)
{
    return (int)(((s64)v * (s64)sc_mille) / 1000);
}

typedef struct {
    int tile_x[BOOTMENU_ENTRY_COUNT];
    int tile_y, tile_w, tile_h;
    int detail_x, detail_y, detail_w, detail_h;
    int bootbtn_x, bootbtn_y, bootbtn_w, bootbtn_h;
    int bar_x, bar_y, bar_w, bar_h;
    int title_y, subtitle_y;
} bm_layout_t;

static bm_layout_t L;

static void layout_compute(void)
{
    sc_mille = fb.width * 1000 / 2560;
    if (sc_mille < 400)
        sc_mille = 400;

    int n = BOOTMENU_ENTRY_COUNT;
    L.tile_w = S(380);
    L.tile_h = S(300);
    int gap = S(48);
    int row_w = n * L.tile_w + (n - 1) * gap;
    int x0 = ((int)fb.width - row_w) / 2;
    L.tile_y = S(430);
    for (int i = 0; i < n; i++)
        L.tile_x[i] = x0 + i * (L.tile_w + gap);

    L.title_y = S(215);
    L.subtitle_y = S(215) + bmui_font_height(2) + S(28);

    L.detail_w = S(1500);
    L.detail_h = S(330);
    L.detail_x = ((int)fb.width - L.detail_w) / 2;
    L.detail_y = S(830);

    L.bootbtn_w = S(430);
    L.bootbtn_h = S(96);
    L.bootbtn_x = L.detail_x + L.detail_w - L.bootbtn_w - S(48);
    L.bootbtn_y = L.detail_y + S(48);

    L.bar_w = L.bootbtn_w;
    L.bar_h = S(14);
    L.bar_x = L.bootbtn_x;
    L.bar_y = L.bootbtn_y + L.bootbtn_h + S(28);
}

/* ---- views ---- */

typedef enum {
    BM_VIEW_BOOT = 0,
    BM_VIEW_LOGS,
    BM_VIEW_SYSTEM,
    BM_VIEW_COUNT
} bm_view_t;

void spikbd_status(int *kbd_live, int *tp_live, u32 *tp_reports);

/* ---- drawing ---- */

static void draw_tile(int i, bool selected, u64 ticks_now)
{
    const bootmenu_entry_desc_t *e = &bm_entries[i];
    int x = L.tile_x[i], y = L.tile_y, w = L.tile_w, h = L.tile_h;
    u32 accent = ((u32)e->accent_r << 16) | ((u32)e->accent_g << 8) | e->accent_b;
    (void)ticks_now;

    if (!e->enabled) {
        bmui_rrect_fill(x, y, w, h, S(28), 0x16191d);
        bmui_rrect_outline(x, y, w, h, S(28), 1, 0x23272d);
    } else if (selected) {
        /* glow: two concentric accent rings, outer fainter */
        bmui_rrect_outline(x - S(10), y - S(10), w + S(20), h + S(20), S(36), S(4), 0x4a3d20);
        bmui_rrect_outline(x - S(4), y - S(4), w + S(8), h + S(8), S(32), S(4), BMUI_ACCENT_HI);
        bmui_rrect_vgrad(x, y, w, h, S(28), BMUI_TILE_TOP, BMUI_TILE_BOT);
    } else {
        bmui_rrect_vgrad(x, y, w, h, S(28), 0x23272d, 0x16191d);
        bmui_rrect_outline(x, y, w, h, S(28), 1, BMUI_BORDER_HI);
    }

    /* icon */
    int isz = S(110);
    u32 icol = e->enabled ? (selected ? accent : BMUI_FG2) : BMUI_DIM;
    bmui_icon((bmui_icon_t)e->icon, x + (w - isz) / 2, y + S(40), isz, icol);

    /* labels */
    u32 tcol = e->enabled ? BMUI_FG : BMUI_DIM;
    bmui_text_center(x + w / 2, y + S(180), tcol, 1, e->title);
    bmui_text_center(x + w / 2, y + S(180) + bmui_font_height(1) + S(8),
                     e->enabled ? BMUI_MUTED : BMUI_DIM, 1, e->subtitle);

    /* direct-key hint, bottom-left corner */
    if (e->enabled) {
        char num[2] = {'1' + (char)i, 0};
        bmui_keycap(x + S(18), y + h - bmui_font_height(1) - S(24), num, BMUI_DIM);
    }
}

static void fmt_uptime(char *out, size_t n, u64 ms);
/* Latest-events tail for the boot view: last console lines, dimmed. */
static void draw_event_tail(int x, int y, int lines_wanted);



/* Shared top chrome: wordmark, centered tab strip, device pill, uptime. */
static void draw_chrome(bm_view_t active, u64 boot_ticks)
{
    int tb_y = S(36);
    bmui_text(S(64), tb_y, BMUI_FG2, 1, "ghidora");
    bmui_text(S(64) + bmui_text_width(1, "ghidora") - bmui_text_width(1, "ora"), tb_y, BMUI_BRAND,
              1, "ora");

    /* tab strip, centered */
    static const char *tab_names[BM_VIEW_COUNT] = {"Boot", "Logs", "System"};
    static const char *tab_keys[BM_VIEW_COUNT] = {"F1", "F2", "F3"};
    int tw = S(150), th = bmui_font_height(1) + S(22), tgap = S(10);
    int strip_w = BM_VIEW_COUNT * tw + (BM_VIEW_COUNT - 1) * tgap;
    int sx = ((int)fb.width - strip_w) / 2;
    for (int i = 0; i < BM_VIEW_COUNT; i++) {
        int tx = sx + i * (tw + tgap);
        bool on = ((bm_view_t)i == active);
        bmui_rrect_fill(tx, tb_y - S(10), tw, th, th / 2, on ? BMUI_SURF3 : BMUI_SURF);
        bmui_rrect_outline(tx, tb_y - S(10), tw, th, th / 2, 1, on ? BMUI_BORDER_HI : BMUI_BORDER);
        int label_w = bmui_text_width(1, tab_names[i]);
        int key_w = bmui_text_width(1, tab_keys[i]);
        int inner = label_w + S(10) + key_w;
        int lx = tx + (tw - inner) / 2;
        bmui_text(lx, tb_y, on ? BMUI_FG : BMUI_DIM, 1, tab_names[i]);
        bmui_text(lx + label_w + S(10), tb_y, BMUI_DIM, 1, tab_keys[i]);
    }

    char up[16];
    fmt_uptime(up, sizeof(up), ticks_to_msecs(get_ticks() - boot_ticks));
    int upw = bmui_text_width(1, up);
    bmui_text((int)fb.width - S(64) - upw, tb_y, BMUI_MUTED, 1, up);

    /* device pill */
    const char *dev = "MacBookAir10,1 - M1";
    int dw = bmui_text_width(1, dev) + S(36);
    int dx = (int)fb.width - S(64) - upw - S(48) - dw;
    bmui_rrect_fill(dx, tb_y - S(8), dw, bmui_font_height(1) + S(16), S(18), BMUI_SURF);
    bmui_rrect_outline(dx, tb_y - S(8), dw, bmui_font_height(1) + S(16), S(18), 1, BMUI_BORDER);
    bmui_text(dx + S(18), tb_y, BMUI_MUTED, 1, dev);
}

static void fmt_uptime(char *out, size_t n, u64 ms)
{
    u32 s = (u32)(ms / 1000);
    snprintf(out, n, "T+%02u:%02u", s / 60, s % 60);
}

static void render_boot(bootmenu_entry_t selected, u32 progress_pct, bool countdown,
                        u64 boot_ticks, bm_view_t active)
{
    /* page background */
    bmui_vgrad(0, 0, fb.width, fb.height, BMUI_BG_TOP, BMUI_BG_BOT);

    draw_chrome(active, boot_ticks);

    /* ---- title ---- */
    bmui_text_center((int)fb.width / 2, L.title_y, BMUI_FG, 2, "Choose an operating system");
    bmui_text_center((int)fb.width / 2, L.subtitle_y, BMUI_MUTED, 1,
                     "Evolution X for Apple silicon - bare-metal ghidora chain");

    /* ---- tiles ---- */
    for (int i = 0; i < BOOTMENU_ENTRY_COUNT; i++)
        draw_tile(i, (bootmenu_entry_t)i == selected, boot_ticks);

    /* ---- detail panel ---- */
    const bootmenu_entry_desc_t *e = &bm_entries[selected];
    u32 accent = ((u32)e->accent_r << 16) | ((u32)e->accent_g << 8) | e->accent_b;
    bmui_rrect_fill(L.detail_x, L.detail_y, L.detail_w, L.detail_h, S(20), BMUI_SURF);
    bmui_rrect_outline(L.detail_x, L.detail_y, L.detail_w, L.detail_h, S(20), 1, BMUI_BORDER);

    int px = L.detail_x + S(48);
    int py = L.detail_y + S(40);
    bmui_text(px, py, BMUI_FG, 1, e->title);
    bmui_text(px + bmui_text_width(1, e->title) + S(24), py, accent, 1, e->subtitle);

    const char *rows[3][2] = {
        {"Loader", e->detail_loader},
        {"Initramfs", e->detail_initramfs},
        {"Notes", e->detail_notes},
    };
    for (int i = 0; i < 3; i++) {
        int ry = py + (i + 1) * (bmui_font_height(1) + S(22));
        bmui_text(px, ry, BMUI_MUTED, 1, rows[i][0]);
        bmui_text(px + S(220), ry, BMUI_FG2, 1, rows[i][1]);
    }

    /* boot button */
    bool btn_live = e->enabled;
    u32 btn_fill = btn_live ? BMUI_ACCENT : BMUI_SURF3;
    bmui_rrect_fill(L.bootbtn_x, L.bootbtn_y, L.bootbtn_w, L.bootbtn_h, S(24), btn_fill);
    if (btn_live)
        bmui_rrect_outline(L.bootbtn_x, L.bootbtn_y, L.bootbtn_w, L.bootbtn_h, S(24), 1,
                           BMUI_ACCENT_HI);
    char boot_label[48];
    snprintf(boot_label, sizeof(boot_label), "Boot %s", e->title);
    bmui_text_center(L.bootbtn_x + L.bootbtn_w / 2,
                     L.bootbtn_y + (L.bootbtn_h - bmui_font_height(1)) / 2,
                     btn_live ? 0x14171b : BMUI_DIM, 1, boot_label);

    /* countdown bar + hint */
    bmui_rrect_fill(L.bar_x, L.bar_y, L.bar_w, L.bar_h, L.bar_h / 2, BMUI_SURF3);
    if (countdown && progress_pct > 0) {
        int fw = (int)((u32)L.bar_w * progress_pct / 100U);
        if (fw > 0)
            bmui_rrect_fill(L.bar_x, L.bar_y, fw, L.bar_h, L.bar_h / 2, BMUI_ACCENT);
    }
    bmui_text(L.bar_x, L.bar_y + L.bar_h + S(14), BMUI_DIM, 1,
              countdown ? "auto-boot countdown - any key or click holds it"
                        : "countdown held - enter or click boots the selection");

    /* ---- bottom hint strip ---- */
    int hy = (int)fb.height - S(110);
    int hx = S(64);
    hx += bmui_text(hx, hy, BMUI_DIM, 1, "<") + S(8);
    hx += bmui_text(hx, hy, BMUI_DIM, 1, ">") + S(18);
    hx += bmui_text(hx, hy, BMUI_MUTED, 1, "select") + S(48);
    bmui_keycap(hx, hy - S(6), "enter", BMUI_MUTED);
    hx += bmui_text_width(1, "enter") + S(24) + S(24);
    hx += bmui_text(hx, hy, BMUI_MUTED, 1, "boot") + S(48);
    bmui_keycap(hx, hy - S(6), "1", BMUI_MUTED);
    hx += bmui_text_width(1, "1") + S(24) + S(4);
    bmui_keycap(hx, hy - S(6), "5", BMUI_MUTED);
    hx += bmui_text_width(1, "5") + S(24) + S(24);
    bmui_text(hx, hy, BMUI_MUTED, 1, "direct boot");

    /* latest events between the detail panel and the hint strip */
    draw_event_tail(S(64), L.detail_y + L.detail_h + S(40), 4);

    fb_update();
}

/* ---- logs view ---- */

#define LOG_SNAP_CAP 32768
static char log_snap[LOG_SNAP_CAP];
#define LOG_MAX_LINES 1200
static u32 log_line_off[LOG_MAX_LINES];
static u32 log_line_len[LOG_MAX_LINES];

/* split snapshot into lines, returns count; offsets relative to log_snap */
static int log_split(size_t n)
{
    int lines = 0;
    u32 start = 0;
    for (u32 i = 0; i < n && lines < LOG_MAX_LINES; i++) {
        if (log_snap[i] == '\n') {
            log_line_off[lines] = start;
            log_line_len[lines] = i - start;
            lines++;
            start = i + 1;
        }
    }
    if (start < n && lines < LOG_MAX_LINES) {
        log_line_off[lines] = start;
        log_line_len[lines] = (u32)n - start;
        lines++;
    }
    return lines;
}

static u32 log_line_color(const char *s, u32 len)
{
    for (u32 i = 0; i + 4 < len; i++) {
        if (!memcmp(s + i, "fail", 4) || !memcmp(s + i, "error", 5) || !memcmp(s + i, "ERROR", 5))
            return 0xf85149;
        if (!memcmp(s + i, "warn", 4) || !memcmp(s + i, "WARN", 4))
            return 0xf07d34;
    }
    return BMUI_FG2;
}

static void draw_event_tail(int x, int y, int lines_wanted)
{
    size_t n = iodev_console_snapshot(log_snap, sizeof(log_snap) - 1);
    int total = log_split(n);
    if (total <= 0)
        return;
    bmui_text(x, y, BMUI_DIM, 1, "latest events");
    int line_h = bmui_font_height(1) + S(6);
    int first = total - lines_wanted;
    if (first < 0)
        first = 0;
    for (int i = first; i < total; i++) {
        char tmp[140];
        u32 len = log_line_len[i] < sizeof(tmp) - 1 ? log_line_len[i] : sizeof(tmp) - 1;
        memcpy(tmp, log_snap + log_line_off[i], len);
        tmp[len] = 0;
        bmui_text(x, y + (i - first + 1) * line_h, log_line_color(tmp, len), 1, tmp);
    }
}

/* scroll_off: lines above the tail (0 = follow newest) */
static void render_logs(bm_view_t active, u64 boot_ticks, int scroll_off)
{
    bmui_vgrad(0, 0, fb.width, fb.height, BMUI_BG_TOP, BMUI_BG_BOT);
    draw_chrome(active, boot_ticks);

    size_t n = iodev_console_snapshot(log_snap, sizeof(log_snap) - 1);
    int total = log_split(n);

    int hy = S(150);
    bmui_text(S(64), hy, BMUI_FG, 2, "Logs");
    char stats[64];
    snprintf(stats, sizeof(stats), "%d lines - console ring - %s", total,
             scroll_off == 0 ? "following" : "scrolled");
    bmui_text(S(64) + bmui_text_width(2, "Logs") + S(40), hy + bmui_font_height(1),
              BMUI_MUTED, 1, stats);

    int line_h = bmui_font_height(1) + S(6);
    int top = hy + bmui_font_height(2) + S(40);
    int bottom = (int)fb.height - S(110);
    int visible = (bottom - top) / line_h;
    if (visible < 1)
        visible = 1;

    int end = total - scroll_off; /* one past last visible line */
    if (end > total)
        end = total;
    if (end < 0)
        end = 0;
    int start = end - visible;
    if (start < 0)
        start = 0;

    int fw = 0;
    {
        u8 *fp; u32 fwid, fh;
        extern void fb_font_info(u8 **ptr, u32 *width, u32 *height);
        fb_font_info(&fp, &fwid, &fh);
        fw = (int)fwid;
    }
    int max_cols = fw > 0 ? ((int)fb.width - S(128)) / fw : 140;
    for (int row = start; row < end; row++) {
        int y = top + (row - start) * line_h;
        u32 len = log_line_len[row];
        char tmp[200];
        u32 cp = len < sizeof(tmp) - 1 ? len : sizeof(tmp) - 1;
        if ((int)cp > max_cols)
            cp = (u32)max_cols;
        memcpy(tmp, log_snap + log_line_off[row], cp);
        tmp[cp] = 0;
        u32 col = log_line_color(tmp, cp);
        bmui_text(S(64), y, col, 1, tmp);
    }

    /* scrollbar hint: proportion indicator on the right edge */
    if (total > visible) {
        int track_x = (int)fb.width - S(48);
        int track_h = bottom - top;
        bmui_rrect_fill(track_x, top, S(8), track_h, S(4), BMUI_SURF3);
        int thumb_h = track_h * visible / total;
        if (thumb_h < S(20))
            thumb_h = S(20);
        int thumb_y = top + (track_h - thumb_h) * start / (total - visible);
        bmui_rrect_fill(track_x, thumb_y, S(8), thumb_h, S(4), BMUI_BORDER_HI);
    }

    int fy = (int)fb.height - S(90);
    bmui_text(S(64), fy, BMUI_DIM, 1, "up/down scroll - end: down at tail - tab: next view - esc: boot");
}

/* ---- system view ---- */

static void sys_card(int x, int y, int w, int h, const char *title, u32 status_col,
                     const char **labels, const char **values, int nrows)
{
    bmui_rrect_fill(x, y, w, h, S(18), BMUI_SURF);
    bmui_rrect_outline(x, y, w, h, S(18), 1, BMUI_BORDER);
    int tx = x + S(36), ty = y + S(30);
    bmui_text(tx, ty, BMUI_FG, 1, title);
    if (status_col)
        bmui_circle_fill(x + w - S(48), ty + bmui_font_height(1) / 2, S(8), status_col);
    for (int i = 0; i < nrows; i++) {
        int ry = ty + (i + 1) * (bmui_font_height(1) + S(16));
        if (ry + bmui_font_height(1) > y + h - S(16))
            break;
        bmui_text(tx, ry, BMUI_MUTED, 1, labels[i]);
        bmui_text(tx + S(320), ry, BMUI_FG2, 1, values[i]);
    }
}

static void render_system(bm_view_t active, u64 boot_ticks)
{
    bmui_vgrad(0, 0, fb.width, fb.height, BMUI_BG_TOP, BMUI_BG_BOT);
    draw_chrome(active, boot_ticks);

    int hy = S(150);
    bmui_text(S(64), hy, BMUI_FG, 2, "System");
    bmui_text(S(64) + bmui_text_width(2, "System") + S(40), hy + bmui_font_height(1), BMUI_MUTED,
              1, "live hardware state - refreshes while visible");

    int cw = ((int)fb.width - S(128) - S(48)) / 2;
    int ch = S(400);
    int x0 = S(64), x1 = x0 + cw + S(48);
    int y0 = hy + bmui_font_height(2) + S(40);
    int y1 = y0 + ch + S(40);

    {
        static const char *labels[] = {"Model", "SoC", "CPU", "Boot chain"};
        static const char *values[] = {"MacBookAir10,1", "Apple M1 (T8103) j313",
                                       "8 cores - 4P + 4E", "m1n1 > ghidora direct"};
        sys_card(x0, y0, cw, ch, "Machine", 0x3fb950, labels, values, 4);
    }

    {
        char res[40], stride_s[40], depth_s[40], scale_s[40];
        snprintf(res, sizeof(res), "%u x %u", fb.width, fb.height);
        snprintf(stride_s, sizeof(stride_s), "%u bytes", fb.stride * 4);
        snprintf(depth_s, sizeof(depth_s), "%u bpp", fb.depth & 0xff);
        snprintf(scale_s, sizeof(scale_s), "%u%% of design", sc_mille / 10);
        static const char *labels[] = {"Mode", "Stride", "Depth", "UI scale"};
        const char *values[] = {res, stride_s, depth_s, scale_s};
        sys_card(x1, y0, cw, ch, "Display", 0x3fb950, labels, values, 4);
    }

    {
        int kbd = 0, tp = 0;
        u32 tp_reports = 0;
        spikbd_status(&kbd, &tp, &tp_reports);
        char cnt_s[40];
        snprintf(cnt_s, sizeof(cnt_s), "%u reports", tp_reports);
        static const char *labels[] = {"Keyboard (spi3)", "Trackpad (spi3)", "Trackpad traffic",
                                       "Console input"};
        const char *values[] = {kbd > 0 ? "live" : "init pending/failed",
                                tp > 0 ? "live" : "no reports yet", cnt_s, "uart/usb-cdc"};
        sys_card(x0, y1, cw, ch, "Input devices", tp > 0 ? 0x3fb950 : 0xf07d34, labels, values, 4);
    }

    {
        int enabled = 0;
        for (int i = 0; i < BOOTMENU_ENTRY_COUNT; i++)
            if (bm_entries[i].enabled)
                enabled++;
        char ent[40], tmo[40];
        snprintf(ent, sizeof(ent), "%d enabled / %d total", enabled, BOOTMENU_ENTRY_COUNT);
        snprintf(tmo, sizeof(tmo), "%u ms", BOOTMENU_DEFAULT_TIMEOUT_MS);
        static const char *labels[] = {"Entries", "Auto-boot timeout", "Default", "Spec"};
        const char *values[] = {ent, tmo, bm_entries[BOOTMENU_ENTRY_ANDROID].id,
                                "evox/Image + j313.dtb"};
        sys_card(x1, y1, cw, ch, "Boot menu", 0x3fb950, labels, values, 4);
    }

    int fy = (int)fb.height - S(90);
    bmui_text(S(64), fy, BMUI_DIM, 1, "tab: next view - esc: boot");
}

/* ---- cursor ---- */

#define CURSOR_W 12
#define CURSOR_H 19
#define CURSOR_SCALE 2

static const u16 cursor_mask[CURSOR_H] = {
    0x800, 0xc00, 0xe00, 0xf00, 0xf80, 0xfc0, 0xfe0, 0xff0, 0xff8, 0xfe0, 0xfc0,
    0x9c0, 0x8e0, 0x0e0, 0x070, 0x070, 0x038, 0x038, 0x000,
};

static u32 cursor_under[CURSOR_W * CURSOR_SCALE * CURSOR_H * CURSOR_SCALE];
static int cursor_x = -1, cursor_y;
static bool cursor_drawn;

static void cursor_save_and_draw(int nx, int ny)
{
    int w = CURSOR_W * CURSOR_SCALE, h = CURSOR_H * CURSOR_SCALE;

    if (cursor_drawn) {
        /* restore underlay */
        for (int row = 0; row < h; row++)
            for (int col = 0; col < w; col++) {
                int px = cursor_x + col, py = cursor_y + row;
                if (px >= 0 && py >= 0 && px < (int)fb.width && py < (int)fb.height)
                    fb.ptr[py * fb.stride + px] = cursor_under[row * w + col];
            }
    }

    /* save new underlay */
    for (int row = 0; row < h; row++)
        for (int col = 0; col < w; col++) {
            int px = nx + col, py = ny + row;
            u32 v = 0;
            if (px >= 0 && py >= 0 && px < (int)fb.width && py < (int)fb.height)
                v = fb.ptr[py * fb.stride + px];
            cursor_under[row * w + col] = v;
        }

    /* shadow pass then white pass */
    for (int pass = 0; pass < 2; pass++)
        for (int row = 0; row < CURSOR_H; row++)
            for (int col = 0; col < CURSOR_W; col++) {
                if (!(cursor_mask[row] & (1u << (11 - col))))
                    continue;
                for (int sy = 0; sy < CURSOR_SCALE; sy++)
                    for (int sx = 0; sx < CURSOR_SCALE; sx++) {
                        int px = nx + col * CURSOR_SCALE + sx;
                        int py = ny + row * CURSOR_SCALE + sy;
                        if (pass == 0) {
                            /* outline: black around edges, one px south-east */
                            if (px + 1 >= 0 && py + 1 >= 0 && px + 1 < (int)fb.width &&
                                py + 1 < (int)fb.height)
                                fb.ptr[(py + 1) * fb.stride + px + 1] = fb_rgb2pixel((rgb_t){0, 0, 0});
                        } else {
                            if (px >= 0 && py >= 0 && px < (int)fb.width && py < (int)fb.height)
                                fb.ptr[py * fb.stride + px] = fb_rgb2pixel((rgb_t){0xff, 0xff, 0xff});
                        }
                    }
            }

    cursor_x = nx;
    cursor_y = ny;
    cursor_drawn = true;
}

/* rows currently covered by the cursor, for partial updates */
static void cursor_rows(int *y0, int *y1)
{
    *y0 = cursor_y;
    *y1 = cursor_y + CURSOR_H * CURSOR_SCALE;
}

/* ---- hit testing ---- */

static bool in_rect(int px, int py, int x, int y, int w, int h)
{
    return px >= x && px < x + w && py >= y && py < y + h;
}

static int tile_at(int px, int py)
{
    for (int i = 0; i < BOOTMENU_ENTRY_COUNT; i++)
        if (in_rect(px, py, L.tile_x[i], L.tile_y, L.tile_w, L.tile_h))
            return i;
    return -1;
}

/* ---- main loop ---- */

bootmenu_entry_t bootmenu_run_with_timeout(u32 timeout_ms)
{
    bootmenu_entry_t selected = BOOTMENU_ENTRY_ANDROID;
    bm_view_t view = BM_VIEW_BOOT;
    int logs_scroll = 0;
    bool countdown_active = (timeout_ms > 0);
    u64 start_ticks = get_ticks();
    u32 last_pct = 100;
    u64 last_live_refresh = 0;

    printf("ghidora: bootmenu ready (default=%s, timeout=%ums)\n", bm_entries[selected].id,
           timeout_ms);
    fb_set_active(false);
    layout_compute();

    /* pointer state */
    int ptr_x = (int)fb.width / 2, ptr_y = (int)fb.height / 2;
    bool pointer_alive = false;
    bootmenu_pointer_t pev;

#define REPAINT()                                                                             \
    do {                                                                                      \
        cursor_drawn = false;                                                                 \
        if (view == BM_VIEW_BOOT) {                                                           \
            render_boot(selected, countdown_active ? last_pct : 0, countdown_active,          \
                        start_ticks, view);                                                   \
        } else if (view == BM_VIEW_LOGS) {                                                    \
            render_logs(view, start_ticks, logs_scroll);                                      \
            fb_update();                                                                      \
        } else {                                                                              \
            render_system(view, start_ticks);                                                 \
            fb_update();                                                                      \
        }                                                                                     \
    } while (0)

    if (timeout_ms == 0)
        goto done;

    REPAINT();

    for (;;) {
        bootmenu_key_t key = bootmenu_poll_key();
        bool need_repaint = false;
        bool interacted = false;

        /* pointer: motion + clicks, meaningful on the boot view */
        if (bootmenu_hid_poll_pointer(&pev)) {
            if (!pointer_alive) {
                pointer_alive = true;
                printf("ghidora: bootmenu pointer live\n");
            }
            if (pev.dx || pev.dy) {
                ptr_x += pev.dx;
                ptr_y += pev.dy;
                if (ptr_x < 0)
                    ptr_x = 0;
                if (ptr_y < 0)
                    ptr_y = 0;
                if (ptr_x >= (int)fb.width)
                    ptr_x = (int)fb.width - 1;
                if (ptr_y >= (int)fb.height)
                    ptr_y = (int)fb.height - 1;
                interacted = true;
            }
            if (pev.button || pev.pressed)
                interacted = true;

            if (view == BM_VIEW_BOOT) {
                int hot = tile_at(ptr_x, ptr_y);
                if (hot >= 0 && bm_entries[hot].enabled && (bootmenu_entry_t)hot != selected) {
                    selected = (bootmenu_entry_t)hot;
                    need_repaint = true;
                    printf("ghidora: bootmenu focus=%s\n", bm_entries[selected].id);
                }
                if (pev.pressed) {
                    countdown_active = false;
                    if (hot >= 0 && bm_entries[hot].enabled) {
                        if ((bootmenu_entry_t)hot == selected) {
                            printf("ghidora: bootmenu selected=%s reason=click\n",
                                   bm_entries[selected].id);
                            goto done;
                        }
                        selected = (bootmenu_entry_t)hot;
                        need_repaint = true;
                    }
                    if (in_rect(ptr_x, ptr_y, L.bootbtn_x, L.bootbtn_y, L.bootbtn_w,
                                L.bootbtn_h) &&
                        bm_entries[selected].enabled) {
                        printf("ghidora: bootmenu selected=%s reason=button\n",
                               bm_entries[selected].id);
                        goto done;
                    }
                }
            } else if (pev.pressed) {
                countdown_active = false;
            }
        }

        if (key != BM_KEY_NONE) {
            countdown_active = false;
            interacted = true;

            /* global view navigation first */
            if (key == BM_KEY_TAB) {
                view = (bm_view_t)(((int)view + 1) % BM_VIEW_COUNT);
                printf("ghidora: bootmenu view=%d\n", (int)view);
                need_repaint = true;
            } else if (key >= BM_KEY_F1 && key <= BM_KEY_F3) {
                bm_view_t target = (bm_view_t)(key - BM_KEY_F1);
                if (target != view) {
                    view = target;
                    printf("ghidora: bootmenu view=%d\n", (int)view);
                    need_repaint = true;
                }
            } else if (key == BM_KEY_ESC && view != BM_VIEW_BOOT) {
                view = BM_VIEW_BOOT;
                need_repaint = true;
            } else if (view == BM_VIEW_BOOT) {
                if (key == BM_KEY_LEFT) {
                    int idx = (int)selected;
                    for (int step = 0; step < BOOTMENU_ENTRY_COUNT; step++) {
                        idx = (idx - 1 + BOOTMENU_ENTRY_COUNT) % BOOTMENU_ENTRY_COUNT;
                        if (bm_entries[idx].enabled)
                            break;
                    }
                    selected = (bootmenu_entry_t)idx;
                    need_repaint = true;
                    printf("ghidora: bootmenu focus=%s\n", bm_entries[selected].id);
                } else if (key == BM_KEY_RIGHT) {
                    int idx = (int)selected;
                    for (int step = 0; step < BOOTMENU_ENTRY_COUNT; step++) {
                        idx = (idx + 1) % BOOTMENU_ENTRY_COUNT;
                        if (bm_entries[idx].enabled)
                            break;
                    }
                    selected = (bootmenu_entry_t)idx;
                    need_repaint = true;
                    printf("ghidora: bootmenu focus=%s\n", bm_entries[selected].id);
                } else if (key == BM_KEY_ENTER) {
                    printf("ghidora: bootmenu selected=%s reason=key\n", bm_entries[selected].id);
                    goto done;
                } else if (key >= BM_KEY_1 && key <= BM_KEY_5) {
                    bootmenu_entry_t direct = (bootmenu_entry_t)(key - BM_KEY_1);
                    if (direct < BOOTMENU_ENTRY_COUNT && bm_entries[direct].enabled) {
                        selected = direct;
                        printf("ghidora: bootmenu selected=%s reason=direct\n",
                               bm_entries[selected].id);
                        goto done;
                    }
                }
            } else if (view == BM_VIEW_LOGS) {
                if (key == BM_KEY_UP) {
                    logs_scroll += 1;
                    need_repaint = true;
                } else if (key == BM_KEY_DOWN) {
                    logs_scroll -= 1;
                    if (logs_scroll < 0)
                        logs_scroll = 0;
                    need_repaint = true;
                }
            }
        }

        (void)interacted;

        /* countdown only ticks on the boot view */
        if (countdown_active && view == BM_VIEW_BOOT) {
            u64 elapsed_ms = ticks_to_msecs(get_ticks() - start_ticks);
            if (elapsed_ms >= timeout_ms) {
                printf("ghidora: bootmenu selected=%s reason=timeout\n", bm_entries[selected].id);
                goto done;
            }
            u32 pct = (u32)(((timeout_ms - elapsed_ms) * 100U) / timeout_ms);
            if (pct + 2U <= last_pct || pct == 0) {
                last_pct = pct;
                need_repaint = true;
            }
        }

        /* live views refresh on a cadence: logs tail moves, system stats tick */
        if (!need_repaint && (view == BM_VIEW_LOGS || view == BM_VIEW_SYSTEM)) {
            u64 since = ticks_to_msecs(get_ticks() - last_live_refresh);
            u32 cadence = view == BM_VIEW_LOGS ? 700 : 1000;
            if (since >= cadence && logs_scroll == 0) {
                need_repaint = true;
            }
        }

        if (need_repaint) {
            last_live_refresh = get_ticks();
            REPAINT();
        }

        /* composite cursor on the boot view once the pointer is alive */
        if (pointer_alive && view == BM_VIEW_BOOT) {
            int ry0_before = cursor_y, ry1_before = cursor_y + CURSOR_H * CURSOR_SCALE;
            cursor_save_and_draw(ptr_x, ptr_y);
            int ry0, ry1;
            cursor_rows(&ry0, &ry1);
            int up0 = ry0_before < ry0 ? ry0_before : ry0;
            int up1 = ry1_before > ry1 ? ry1_before : ry1;
            if (up0 < 0)
                up0 = 0;
            if (up1 > (int)fb.height)
                up1 = (int)fb.height;
            if (cursor_drawn && up1 > up0)
                fb_update_rows((u32)up0, (u32)(up1 - up0));
        }
    }

done:
    fb_set_active(true);
    return selected;
#undef REPAINT
}

bootmenu_entry_t bootmenu_run(void)
{
    return bootmenu_run_with_timeout(BOOTMENU_DEFAULT_TIMEOUT_MS);
}
