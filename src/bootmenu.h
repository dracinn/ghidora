/* SPDX-License-Identifier: MIT */
/* Ghidora graphical boot menu (runtime v0).
 *
 * Driven by v1 entry descriptors matching apple-silicon-multios
 * interfaces/boot-manifest-v1.md. Input uses a transport-agnostic key
 * polling API: UART / DockChannel / USB-CDC work immediately, and the
 * future j313 Apple SPI HID keyboard driver plugs in via
 * bootmenu_hid_poll_key().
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
} bootmenu_key_t;

typedef struct {
    const char *id;
    const char *title;
    const char *subtitle;
    bool enabled;
    u8 accent_r;
    u8 accent_g;
    u8 accent_b;
} bootmenu_entry_desc_t;

/* Default timeout (ms) before auto-booting the default entry if no input arrives. */
#define BOOTMENU_DEFAULT_TIMEOUT_MS 3000U

/* Transport-agnostic non-blocking key poll (console iodevs + optional HID). */
bootmenu_key_t bootmenu_poll_key(void);

/* Weak hook for board-specific HID drivers (e.g. j313 Apple SPI keyboard). */
bootmenu_key_t bootmenu_hid_poll_key(void);

/* Render menu and wait up to timeout_ms for selection (0 = immediate default). */
bootmenu_entry_t bootmenu_run_with_timeout(u32 timeout_ms);

/* Default entry point called from main.c. */
bootmenu_entry_t bootmenu_run(void);

#endif
