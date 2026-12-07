/* SPDX-License-Identifier: MIT */
/* Boot environment: OpenBoot-style graphical boot menu, in-tree module.
 * Runs after payload scan, before the jump to next_stage.entry.
 * Stage 1 scope: render entries on the panel; input arrives in later stages. */
#ifndef BOOTMENU_H
#define BOOTMENU_H
#include "types.h"

/* Boot targets the menu can represent. Windows is reserved for the future
 * chainload into the UEFI/execute-window machinery. */
typedef enum {
    BOOTMENU_ENTRY_ANDROID,
    BOOTMENU_ENTRY_RECOVERY,
    BOOTMENU_ENTRY_LINUX,
    BOOTMENU_ENTRY_WINDOWS,
    BOOTMENU_ENTRY_COUNT
} bootmenu_entry_t;

/* Draw the menu on the live framebuffer and return the chosen entry.
 * Until input exists this renders once and returns the default entry:
 * the visual milestone that proves the integration surface. */
bootmenu_entry_t bootmenu_run(void);

#endif
