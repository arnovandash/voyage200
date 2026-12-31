#include "flashfs.h"
#include "flash.h"
#include "lib.h"
#include "rtc.h"

#define HDR_SIZE ((uint32_t)sizeof(struct ffs_hdr))

static inline uint32_t align2(uint32_t n) { return (n + 1u) & ~1u; }
static inline int is_live(const struct ffs_hdr *h)
{
    return h->magic == FFS_MAGIC && (h->flags & (FFS_FLAG_COMMIT | FFS_FLAG_ALIVE)) == FFS_FLAG_ALIVE;
}

static int valid_name(const char *name)
{
    if (!name || !*name) return 0;
    size_t n = strlen(name);
    if (n > FFS_NAME_MAX) return 0;
    for (size_t i = 0; i < n; i++) {
        if (name[i] == '/') return 0;
    }
    return 1;
}

/* Scan all sectors for a live committed record matching name. */
static int find_live(const char *name, uint32_t *out_addr, struct ffs_hdr *out_hdr)
{
    size_t nlen = strlen(name);
    for (uint32_t s = 0; s < FLASH_FS_SECTORS; s++) {
        uint32_t base = FLASH_FS_BASE + s * FLASH_SECTOR_SIZE;
        uint32_t end  = base + FLASH_SECTOR_SIZE;
        uint32_t off  = base;
        while (off + HDR_SIZE <= end) {
            const struct ffs_hdr *h = (const struct ffs_hdr *)(uintptr_t)off;
            if (h->magic == 0xFFFFFFFFu) break;           /* free tail of sector */
            if (h->magic != FFS_MAGIC) break;             /* unknown/corrupt tail */
            uint32_t rec_size = HDR_SIZE + align2(h->data_len);
            if (rec_size < HDR_SIZE || off + rec_size > end) break;
            if (is_live(h) && h->name_len == nlen && memcmp(h->name, name, nlen) == 0) {
                if (out_addr) *out_addr = off;
                if (out_hdr)  memcpy(out_hdr, h, HDR_SIZE);
                return FFS_OK;
            }
            off += rec_size;
        }
    }
    return FFS_ENOENT;
}

/* Find the free tail offset in a sector (returns end if full). */
static uint32_t sector_tail(uint32_t s, int *has_live)
{
    uint32_t base = FLASH_FS_BASE + s * FLASH_SECTOR_SIZE;
    uint32_t end  = base + FLASH_SECTOR_SIZE;
    uint32_t off  = base;
    if (has_live) *has_live = 0;
    while (off + HDR_SIZE <= end) {
        const struct ffs_hdr *h = (const struct ffs_hdr *)(uintptr_t)off;
        if (h->magic == 0xFFFFFFFFu) return off;
        if (h->magic != FFS_MAGIC) return end;
        uint32_t rec_size = HDR_SIZE + align2(h->data_len);
        if (rec_size < HDR_SIZE || off + rec_size > end) return end;
        if (has_live && is_live(h)) *has_live = 1;
        off += rec_size;
    }
    return end;
}

static int find_space(uint32_t need, uint32_t *out_addr)
{
    int reclaim_sector = -1;
    for (uint32_t s = 0; s < FLASH_FS_SECTORS; s++) {
        uint32_t base = FLASH_FS_BASE + s * FLASH_SECTOR_SIZE;
        uint32_t end  = base + FLASH_SECTOR_SIZE;
        int has_live = 0;
        uint32_t tail = sector_tail(s, &has_live);
        if (end - tail >= need) {
            *out_addr = tail;
            return FFS_OK;
        }
        if (!has_live && tail != base && reclaim_sector < 0)
            reclaim_sector = (int)s;
    }
    if (reclaim_sector >= 0) {
        uint32_t base = FLASH_FS_BASE + (uint32_t)reclaim_sector * FLASH_SECTOR_SIZE;
        if (flash_erase_sector(base) != 0) return FFS_EIO;
        if (need <= FLASH_SECTOR_SIZE) {
            *out_addr = base;
            return FFS_OK;
        }
    }
    return FFS_ENOSPC;
}

int ffs_stat(const char *name, uint32_t *size, uint32_t *mtime)
{
    if (!valid_name(name)) return FFS_EINVAL;
    struct ffs_hdr h;
    int r = find_live(name, 0, &h);
    if (r) return r;
    if (size)  *size = h.data_len;
    if (mtime) *mtime = h.mtime;
    return FFS_OK;
}

int ffs_read(const char *name, uint32_t off, void *buf, uint32_t len, uint32_t *got)
{
    if (got) *got = 0;
    if (!valid_name(name)) return FFS_EINVAL;
    uint32_t addr;
    struct ffs_hdr h;
    int r = find_live(name, &addr, &h);
    if (r) return r;
    if (off >= h.data_len) return FFS_OK;
    uint32_t n = h.data_len - off;
    if (n > len) n = len;
    if (n) memcpy(buf, (const void *)(uintptr_t)(addr + HDR_SIZE + off), n);
    if (got) *got = n;
    return FFS_OK;
}

int ffs_write(const char *name, const void *buf, uint32_t len)
{
    if (!valid_name(name)) return FFS_EINVAL;
    uint32_t need = HDR_SIZE + align2(len);
    if (need > FLASH_SECTOR_SIZE) return FFS_ENOSPC;

    uint32_t old_addr = 0;
    int had_old = (find_live(name, &old_addr, 0) == FFS_OK);

    uint32_t dst_addr;
    int r = find_space(need, &dst_addr);
    if (r) return r;

    struct ffs_hdr h;
    memset(&h, 0xFF, sizeof h);
    h.magic    = FFS_MAGIC;
    h.flags    = 0xFFFFu;                  /* commit after payload is written */
    h.name_len = (uint16_t)strlen(name);
    h.data_len = len;
    h.mtime    = rtc_now();
    memset(h.name, 0, sizeof h.name);
    memcpy(h.name, name, h.name_len);

    if (flash_write_words(dst_addr, &h, HDR_SIZE) != 0) return FFS_EIO;
    if (len && flash_write_words(dst_addr + HDR_SIZE, buf, len) != 0) return FFS_EIO;

    uint16_t committed = (uint16_t)(0xFFFFu & ~FFS_FLAG_COMMIT);
    if (flash_write_words(dst_addr + 4, &committed, 2) != 0) return FFS_EIO;

    if (had_old) {
        uint16_t dead = (uint16_t)(0xFFFFu & ~(FFS_FLAG_COMMIT | FFS_FLAG_ALIVE));
        if (flash_write_words(old_addr + 4, &dead, 2) != 0) return FFS_EIO;
    }
    return FFS_OK;
}

int ffs_delete(const char *name)
{
    if (!valid_name(name)) return FFS_EINVAL;
    uint32_t addr;
    int r = find_live(name, &addr, 0);
    if (r) return r;
    uint16_t dead = (uint16_t)(0xFFFFu & ~(FFS_FLAG_COMMIT | FFS_FLAG_ALIVE));
    return flash_write_words(addr + 4, &dead, 2) == 0 ? FFS_OK : FFS_EIO;
}

int ffs_list(void (*cb)(const char *name, uint32_t size, void *ctx), void *ctx)
{
    for (uint32_t s = 0; s < FLASH_FS_SECTORS; s++) {
        uint32_t base = FLASH_FS_BASE + s * FLASH_SECTOR_SIZE;
        uint32_t end  = base + FLASH_SECTOR_SIZE;
        uint32_t off  = base;
        while (off + HDR_SIZE <= end) {
            const struct ffs_hdr *h = (const struct ffs_hdr *)(uintptr_t)off;
            if (h->magic == 0xFFFFFFFFu) break;
            if (h->magic != FFS_MAGIC) break;
            uint32_t rec_size = HDR_SIZE + align2(h->data_len);
            if (rec_size < HDR_SIZE || off + rec_size > end) break;
            if (is_live(h)) {
                char nm[32];
                uint16_t nl = h->name_len < 31 ? h->name_len : 31;
                memcpy(nm, h->name, nl);
                nm[nl] = 0;
                cb(nm, h->data_len, ctx);
            }
            off += rec_size;
        }
    }
    return FFS_OK;
}

int ffs_stats(uint32_t *live_files, uint32_t *live_bytes, uint32_t *used_sectors)
{
    uint32_t nf = 0, nb = 0, us = 0;
    for (uint32_t s = 0; s < FLASH_FS_SECTORS; s++) {
        uint32_t base = FLASH_FS_BASE + s * FLASH_SECTOR_SIZE;
        uint32_t end  = base + FLASH_SECTOR_SIZE;
        uint32_t off  = base;
        int any = 0;
        while (off + HDR_SIZE <= end) {
            const struct ffs_hdr *h = (const struct ffs_hdr *)(uintptr_t)off;
            if (h->magic == 0xFFFFFFFFu) break;
            if (h->magic != FFS_MAGIC) break;
            uint32_t rec_size = HDR_SIZE + align2(h->data_len);
            if (rec_size < HDR_SIZE || off + rec_size > end) break;
            any = 1;
            if (is_live(h)) {
                nf++;
                nb += h->data_len;
            }
            off += rec_size;
        }
        if (any) us++;
    }
    if (live_files)   *live_files = nf;
    if (live_bytes)   *live_bytes = nb;
    if (used_sectors) *used_sectors = us;
    return FFS_OK;
}

int ffs_format(void)
{
    for (uint32_t s = 0; s < FLASH_FS_SECTORS; s++) {
        uint32_t base = FLASH_FS_BASE + s * FLASH_SECTOR_SIZE;
        const uint32_t *p = (const uint32_t *)(uintptr_t)base;
        if (*p != 0xFFFFFFFFu) {
            if (flash_erase_sector(base) != 0) return FFS_EIO;
        }
    }
    return FFS_OK;
}
