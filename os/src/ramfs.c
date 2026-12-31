#include "ramfs.h"
#include "lib.h"

struct ram_slot {
    uint8_t  used;
    uint16_t len;
    char     name[RAMFS_NAME_MAX + 1];
    uint8_t  data[RAMFS_MAX_SIZE];
};

static struct ram_slot slots[RAMFS_SLOTS];

static int find_slot(const char *name)
{
    for (int i = 0; i < RAMFS_SLOTS; i++) {
        if (slots[i].used && !strcmp(slots[i].name, name)) return i;
    }
    return -1;
}

static int valid_name(const char *name)
{
    if (!name || !*name) return 0;
    size_t n = strlen(name);
    if (n > RAMFS_NAME_MAX) return 0;
    for (size_t i = 0; i < n; i++) if (name[i] == '/') return 0;
    return 1;
}

int ramfs_stat(const char *name, uint32_t *size)
{
    if (!valid_name(name)) return RAMFS_EINVAL;
    int i = find_slot(name);
    if (i < 0) return RAMFS_ENOENT;
    if (size) *size = slots[i].len;
    return RAMFS_OK;
}

int ramfs_read(const char *name, uint32_t off, void *buf, uint32_t len, uint32_t *got)
{
    if (got) *got = 0;
    if (!valid_name(name)) return RAMFS_EINVAL;
    int i = find_slot(name);
    if (i < 0) return RAMFS_ENOENT;
    if (off >= slots[i].len) return RAMFS_OK;
    uint32_t n = slots[i].len - off;
    if (n > len) n = len;
    if (n) memcpy(buf, slots[i].data + off, n);
    if (got) *got = n;
    return RAMFS_OK;
}

int ramfs_write(const char *name, uint32_t off, const void *buf, uint32_t len, int trunc)
{
    if (!valid_name(name)) return RAMFS_EINVAL;
    int i = find_slot(name);
    if (i < 0) {
        for (int k = 0; k < RAMFS_SLOTS; k++) if (!slots[k].used) { i = k; break; }
        if (i < 0) return RAMFS_ENOSPC;
        slots[i].used = 1;
        slots[i].len = 0;
        size_t nl = strlen(name);
        memcpy(slots[i].name, name, nl + 1);
    } else if (trunc) {
        slots[i].len = 0;
    }
    if (off > RAMFS_MAX_SIZE || len > RAMFS_MAX_SIZE - off) return RAMFS_ENOSPC;
    if (len) memcpy(slots[i].data + off, buf, len);
    if (off + len > slots[i].len) slots[i].len = (uint16_t)(off + len);
    return RAMFS_OK;
}

int ramfs_delete(const char *name)
{
    if (!valid_name(name)) return RAMFS_EINVAL;
    int i = find_slot(name);
    if (i < 0) return RAMFS_ENOENT;
    slots[i].used = 0;
    slots[i].len = 0;
    return RAMFS_OK;
}

int ramfs_list(void (*cb)(const char *name, uint32_t size, void *ctx), void *ctx)
{
    for (int i = 0; i < RAMFS_SLOTS; i++) {
        if (slots[i].used) cb(slots[i].name, slots[i].len, ctx);
    }
    return RAMFS_OK;
}

int ramfs_stats(uint32_t *used_slots, uint32_t *used_bytes)
{
    uint32_t ns = 0, nb = 0;
    for (int i = 0; i < RAMFS_SLOTS; i++) {
        if (slots[i].used) { ns++; nb += slots[i].len; }
    }
    if (used_slots) *used_slots = ns;
    if (used_bytes) *used_bytes = nb;
    return RAMFS_OK;
}
