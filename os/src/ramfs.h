/* Tiny /tmp RAMFS: 4 files x 1 KB each (4 KB total .bss). */
#pragma once
#include <stdint.h>

#define RAMFS_SLOTS    4
#define RAMFS_MAX_SIZE 1024
#define RAMFS_NAME_MAX 24

#define RAMFS_OK      0
#define RAMFS_ENOENT (-2)
#define RAMFS_EINVAL (-3)
#define RAMFS_ENOSPC (-4)

int ramfs_stat(const char *name, uint32_t *size);
int ramfs_read(const char *name, uint32_t off, void *buf, uint32_t len, uint32_t *got);
int ramfs_write(const char *name, uint32_t off, const void *buf, uint32_t len, int trunc);
int ramfs_delete(const char *name);
int ramfs_list(void (*cb)(const char *name, uint32_t size, void *ctx), void *ctx);
int ramfs_stats(uint32_t *used_slots, uint32_t *used_bytes);
