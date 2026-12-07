/* SPDX-License-Identifier: GPL-2.0-only */

#ifndef BOOT_STORAGE_H
#define BOOT_STORAGE_H

#include "types.h"

struct kernel_header;

int boot_storage_load(const char *spec, struct kernel_header **kernel, void **fdt);
int boot_storage_dump_log(const char *uuid, const char *path, const void *data, size_t len,
                          bool manage_nvme);

#endif
