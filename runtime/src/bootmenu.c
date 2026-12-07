/* SPDX-License-Identifier: MIT */
#include "bootmenu.h"
#include "fb.h"
#include "iodev.h"
#include "string.h"
#include "utils.h"

/* j313 panel: 2560x1664. Device geometry lives here, not in drawing logic. */
#define BM_MARGIN_X     128U
#define BM_MARGIN_Y     160U
#define BM_TILE_W       420U
#define BM_TILE_H       300U
#define BM_TILE_GAP      40U
#define BM_BORDER_PX      6U
#define BM_ACCENT_H      10U
#define BM_PROGRESS_H     6U

static const bootmenu_entry_desc_t bm_entries[BOOTMENU_ENTRY_COUNT] = {
    [BOOTMENU_ENTRY_ANDROID] = {
        .id = "android",
        .title = "Evolution X",
        .subtitle = "Android",
        .enabled = true,
        .accent_r = 0x33, .accent_g = 0xcc, .accent_b = 0xff,
    },
    [BOOTMENU_ENTRY_ANDROID_RECOVERY] = {
        .id = "android-recovery",
        .title = "OrangeFox",
        .subtitle = "Recovery",
        .enabled = true,
        .accent_r = 0xff, .accent_g = 0x88, .accent_b = 0x22,
    },
    [BOOTMENU_ENTRY_ANDROID_SMOKE] = {
        .id = "android-smoke",
        .title = "Smoke Test",
        .subtitle = "Diagnostic",
        .enabled = true,
        .accent_r = 0x44, .accent_g = 0xdd, .accent_b = 0x66,
    },
    [BOOTMENU_ENTRY_LINUX] = {
        .id = "linux",
        .title = "Linux",
        .subtitle = "Not installed",
        .enabled = false,
        .accent_r = 0xcc, .accent_g = 0xcc, .accent_b = 0xcc,
    },
    [BOOTMENU_ENTRY_WINDOWS] = {
        .id = "windows",
        .title = "Windows",
        .subtitle = "Reserved",
        .enabled = false,
        .accent_r = 0x66, .accent_g = 0x99, .accent_b = 0xff,
    },
};

__attribute__((weak)) bootmenu_key_t bootmenu_hid_poll_key(void)
{
    return BM_KEY_NONE;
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
            continue;
        }

        switch (ch) {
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

static bootmenu_entry_t step_enabled(bootmenu_entry_t cur, int dir)
{
    int idx = (int)cur;
    for (int step = 0; step < BOOTMENU_ENTRY_COUNT; step++) {
        idx = (idx + dir + BOOTMENU_ENTRY_COUNT) % BOOTMENU_ENTRY_COUNT;
        if (bm_entries[idx].enabled)
            return (bootmenu_entry_t)idx;
    }
    return cur;
}

static void render_menu(bootmenu_entry_t selected, u32 progress_pct)
{
    rgb_t bg = {0x10, 0x10, 0x14};
    rgb_t tile_active = {0x28, 0x2a, 0x36};
    rgb_t tile_idle = {0x1c, 0x1c, 0x24};
    rgb_t tile_disabled = {0x14, 0x14, 0x1a};
    rgb_t border_sel = {0xf0, 0xf4, 0xff};

    fb_clear(bg);

    for (int i = 0; i < BOOTMENU_ENTRY_COUNT; i++) {
        const bootmenu_entry_desc_t *e = &bm_entries[i];
        u32 x = BM_MARGIN_X + (u32)i * (BM_TILE_W + BM_TILE_GAP);
        u32 y = BM_MARGIN_Y;
        rgb_t accent = {e->accent_r, e->accent_g, e->accent_b};

        if ((bootmenu_entry_t)i == selected) {
            fb_fill(x - BM_BORDER_PX, y - BM_BORDER_PX,
                    BM_TILE_W + 2U * BM_BORDER_PX, BM_TILE_H + 2U * BM_BORDER_PX, border_sel);
            fb_fill(x, y, BM_TILE_W, BM_TILE_H, tile_active);
            if (progress_pct > 0 && progress_pct <= 100) {
                u32 bar_w = (BM_TILE_W * progress_pct) / 100U;
                fb_fill(x, y + BM_TILE_H - BM_PROGRESS_H, bar_w, BM_PROGRESS_H, accent);
            }
        } else {
            fb_fill(x, y, BM_TILE_W, BM_TILE_H, e->enabled ? tile_idle : tile_disabled);
        }

        fb_fill(x, y, BM_TILE_W, BM_ACCENT_H, accent);
    }

    fb_update();
}

bootmenu_entry_t bootmenu_run_with_timeout(u32 timeout_ms)
{
    bootmenu_entry_t selected = BOOTMENU_ENTRY_ANDROID;
    bool countdown_active = (timeout_ms > 0);
    u64 start_ticks = get_ticks();
    u32 last_pct = 100;

    printf("ghidora: bootmenu ready (default=%s, timeout=%ums)\n",
           bm_entries[selected].id, timeout_ms);
    fb_set_active(false);
    render_menu(selected, countdown_active ? 100U : 0U);

    if (timeout_ms == 0)
        goto done;

    for (;;) {
        bootmenu_key_t key = bootmenu_poll_key();
        if (key != BM_KEY_NONE) {
            countdown_active = false;
            if (key == BM_KEY_LEFT) {
                selected = step_enabled(selected, -1);
                render_menu(selected, 0);
                printf("ghidora: bootmenu focus=%s\n", bm_entries[selected].id);
            } else if (key == BM_KEY_RIGHT) {
                selected = step_enabled(selected, +1);
                render_menu(selected, 0);
                printf("ghidora: bootmenu focus=%s\n", bm_entries[selected].id);
            } else if (key == BM_KEY_ENTER) {
                printf("ghidora: bootmenu selected=%s reason=key\n", bm_entries[selected].id);
                goto done;
            } else if (key >= BM_KEY_1 && key <= BM_KEY_5) {
                bootmenu_entry_t direct = (bootmenu_entry_t)(key - BM_KEY_1);
                if (direct < BOOTMENU_ENTRY_COUNT && bm_entries[direct].enabled) {
                    selected = direct;
                    render_menu(selected, 0);
                    printf("ghidora: bootmenu selected=%s reason=direct\n", bm_entries[selected].id);
                    goto done;
                }
            }
            continue;
        }

        if (countdown_active) {
            u64 elapsed_ms = ticks_to_msecs(get_ticks() - start_ticks);
            if (elapsed_ms >= timeout_ms) {
                printf("ghidora: bootmenu selected=%s reason=timeout\n", bm_entries[selected].id);
                goto done;
            }
            u32 pct = (u32)(((timeout_ms - elapsed_ms) * 100U) / timeout_ms);
            if (pct + 5U <= last_pct) {
                last_pct = pct;
                render_menu(selected, pct);
            }
        }
    }

done:
    fb_set_active(true);
    return selected;
}

bootmenu_entry_t bootmenu_run(void)
{
    return bootmenu_run_with_timeout(BOOTMENU_DEFAULT_TIMEOUT_MS);
}
