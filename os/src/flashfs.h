/* Log-structured NOR flash filesystem for /home ($280000-$5FFFFF).
 * Zero resident RAM directory table: scans record headers directly from XIP flash. */
#pragma once
#include <stdint.h>

#define FFS_NAME_MAX 31
#define FFS_MAGIC    0x56324631u   /* "V2F1" */
#define FFS_FLAG_COMMIT 0x0001u    /* cleared (0) once header+data are written */
#define FFS_FLAG_ALIVE  0x0002u    /* cleared (0) once deleted or superseded */

struct ffs_hdr {
    uint32_t magic;
    uint16_t flags;
    uint16_t name_len;
    uint32_t data_len;
    uint32_t mtime;
    char     name[32];
};

/* Return codes */
#define FFS_OK      0
#define FFS_ENOENT (-2)
#define FFS_EINVAL (-3)
#define FFS_ENOSPC (-4)
#define FFS_EIO    (-5)

int ffs_stat(const char *name, uint32_t *size, uint32_t *mtime);
int ffs_read(const char *name, uint32_t off, void *buf, uint32_t len, uint32_t *got);
int ffs_write(const char *name, const void *buf, uint32_t len);
int ffs_delete(const char *name);
int ffs_list(void (*cb)(const char *name, uint32_t size, void *ctx), void *ctx);
int ffs_stats(uint32_t *live_files, uint32_t *live_bytes, uint32_t *used_sectors);
int ffs_format(void);
