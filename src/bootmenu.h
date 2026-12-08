/* SPDX-License-Identifier: MIT */
/* Ghidora graphical boot menu (runtime v1).
 *
 * OpenBoot-inspired tile interface over the bare-metal bmui toolkit.
 * Input is transport-agnostic: UART / DockChannel / USB-CDC byte streams
 * work immediately, and the board HID driver (j313 Apple SPI keyboard +
 * trackpad) plugs in through the two weak hooks below.
 */
#ifndef BOOTMENU_H
#define BOOTMENU_H

#include "types.h"

typedef enum {
    BOOTMENU_ENTRY_ANDROID = 0,
    BOOTMENU_ENTRY_ANDROID_RECOVERY,
    BOOTMENU_ENTRY_ANDROID_SMOKE,
    BOOTMENU_ENTRY_LINUX,
    BOOTMENU_ENTRY_WINDOWS,
    BOOTMENU_ENTRY_COUNT
} bootmenu_entry_t;

typedef enum {
    BM_KEY_NONE = 0,
    BM_KEY_LEFT,
    BM_KEY_RIGHT,
    BM_KEY_ENTER,
    BM_KEY_1,
    BM_KEY_2,
    BM_KEY_3,
    BM_KEY_4,
    BM_KEY_5,
    BM_KEY_UP,
    BM_KEY_DOWN,
    BM_KEY_TAB,
    BM_KEY_ESC,
    BM_KEY_F1,
    BM_KEY_F2,
    BM_KEY_F3,
} bootmenu_key_t;

typedef enum {
    BM_ICON_ANDROID = 0,
    BM_ICON_GEAR,
    BM_ICON_PULSE,
    BM_ICON_TERMINAL,
    BM_ICON_WINDOWS,
} bootmenu_icon_t;

typedef struct {
    const char *id;
    const char *title;
    const char *subtitle;
    bool enabled;
    bootmenu_icon_t icon;
    u8 accent_r;
    u8 accent_g;
    u8 accent_b;
    /* detail-panel rows, terse facts about what booting this entry means */
    const char *detail_loader;
    const char *detail_initramfs;
    const char *detail_notes;
} bootmenu_entry_desc_t;

/* Pointer state as accumulated by the menu loop. HID drivers fill relative
 * motion deltas in screen pixels plus the primary-button state. */
typedef struct {
    s32 dx;
    s32 dy;
    bool button;   /* primary button currently held */
    bool pressed;  /* edge: button went down since the previous poll */
    bool released; /* edge: button came up since the previous poll */
} bootmenu_pointer_t;

/* Default timeout (ms) before auto-booting the default entry if no input arrives. */
#define BOOTMENU_DEFAULT_TIMEOUT_MS 15000U

/* Transport-agnostic non-blocking key poll (console iodevs + optional HID). */
bootmenu_key_t bootmenu_poll_key(void);

/* Weak hooks for board-specific HID drivers (j313 Apple SPI keyboard/trackpad). */
bootmenu_key_t bootmenu_hid_poll_key(void);

/* Weak hook for pointer motion/buttons. Returns true when the device is
 * present, filling *out with motion accumulated since the previous call. */
bool bootmenu_hid_poll_pointer(bootmenu_pointer_t *out);

/* Render menu and wait up to timeout_ms for selection (0 = immediate default). */
bootmenu_entry_t bootmenu_run_with_timeout(u32 timeout_ms);

/* Default entry point called from main.c. */
bootmenu_entry_t bootmenu_run(void);

#endif
