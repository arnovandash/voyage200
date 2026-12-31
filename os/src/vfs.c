#include "vfs.h"
#include "console.h"
#include "file.h"
#include "flashfs.h"
#include "hw.h"
#include "kbd.h"
#include "lib.h"
#include "ramfs.h"

#define HOME_WBUF_SIZE 2048

struct vfs_fd {
    uint8_t  used;
    uint8_t  mnt;
    uint8_t  flags;
    uint8_t  dirty;
    uint32_t pos;
    uint32_t wlen;
    char     name[32];
};

static struct vfs_fd fds[VFS_MAX_FDS];
static char cwd[VFS_PATH_MAX];
static uint8_t home_wbuf[HOME_WBUF_SIZE];
static int8_t home_wbuf_fd = -1;

static int ffs_to_vfs(int r)
{
    switch (r) {
        case FFS_OK:     return VFS_OK;
        case FFS_ENOENT: return VFS_ENOENT;
        case FFS_EINVAL: return VFS_EINVAL;
        case FFS_ENOSPC: return VFS_ENOSPC;
        default:         return VFS_EIO;
    }
}

static int ram_to_vfs(int r)
{
    switch (r) {
        case RAMFS_OK:     return VFS_OK;
        case RAMFS_ENOENT: return VFS_ENOENT;
        case RAMFS_EINVAL: return VFS_EINVAL;
        case RAMFS_ENOSPC: return VFS_ENOSPC;
        default:           return VFS_EIO;
    }
}

void vfs_init(void)
{
    memset(fds, 0, sizeof fds);
    home_wbuf_fd = -1;
    memcpy(cwd, "/home", 6);
    for (int i = 0; i < 3; i++) {
        fds[i].used = 1;
        fds[i].mnt = VFS_MNT_DEV_TTY;
        fds[i].flags = VFS_O_RDWR;
    }
}

const char *vfs_getcwd(void) { return cwd; }

int vfs_resolve(const char *path, char *out, size_t max)
{
    if (!path || !*path || max < 2) return VFS_EINVAL;
    char tmp[VFS_PATH_MAX];
    size_t len = 0;

    if (path[0] == '/') {
        tmp[0] = 0;
    } else {
        len = strlen(cwd);
        if (len >= sizeof tmp) return VFS_EINVAL;
        memcpy(tmp, cwd, len + 1);
    }

    const char *p = path;
    while (*p) {
        while (*p == '/') p++;
        if (!*p) break;
        const char *seg = p;
        while (*p && *p != '/') p++;
        size_t slen = (size_t)(p - seg);

        if (slen == 1 && seg[0] == '.') continue;
        if (slen == 2 && seg[0] == '.' && seg[1] == '.') {
            while (len > 0 && tmp[len - 1] != '/') len--;
            if (len > 0) len--;
            tmp[len] = 0;
            continue;
        }
        if (len + 1 + slen >= sizeof tmp || len + 1 + slen >= max) return VFS_EINVAL;
        tmp[len++] = '/';
        memcpy(tmp + len, seg, slen);
        len += slen;
        tmp[len] = 0;
    }

    if (len == 0) { out[0] = '/'; out[1] = 0; }
    else memcpy(out, tmp, len + 1);
    return VFS_OK;
}

int vfs_mount_of(const char *abs_path, const char **rel_name)
{
    static const char *const empty = "";
    if (rel_name) *rel_name = empty;

    if (!strcmp(abs_path, "/home")) return VFS_MNT_HOME;
    if (!memcmp(abs_path, "/home/", 6)) {
        if (rel_name) *rel_name = abs_path + 6;
        return VFS_MNT_HOME;
    }
    if (!strcmp(abs_path, "/tmp")) return VFS_MNT_TMP;
    if (!memcmp(abs_path, "/tmp/", 5)) {
        if (rel_name) *rel_name = abs_path + 5;
        return VFS_MNT_TMP;
    }
    if (!strcmp(abs_path, "/mnt/pi")) return VFS_MNT_PI;
    if (!memcmp(abs_path, "/mnt/pi/", 8)) {
        if (rel_name) *rel_name = abs_path + 8;
        return VFS_MNT_PI;
    }
    if (!strcmp(abs_path, "/dev/tty")) return VFS_MNT_DEV_TTY;
    if (!strcmp(abs_path, "/dev/null")) return VFS_MNT_DEV_NULL;
    if (!strcmp(abs_path, "/bin") || !memcmp(abs_path, "/bin/", 5)) {
        if (rel_name && abs_path[4] == '/') *rel_name = abs_path + 5;
        return VFS_MNT_BIN;
    }
    return VFS_MNT_NONE;
}

int vfs_chdir(const char *path)
{
    char abs[VFS_PATH_MAX];
    int r = vfs_resolve(path, abs, sizeof abs);
    if (r) return r;
    const char *rel = 0;
    int m = vfs_mount_of(abs, &rel);
    if (!strcmp(abs, "/") || !strcmp(abs, "/mnt") || !strcmp(abs, "/dev") ||
        ((m == VFS_MNT_HOME || m == VFS_MNT_TMP || m == VFS_MNT_PI || m == VFS_MNT_BIN) && !*rel)) {
        memcpy(cwd, abs, strlen(abs) + 1);
        return VFS_OK;
    }
    return VFS_ENOENT;
}

static int alloc_fd(void)
{
    for (int i = 3; i < VFS_MAX_FDS; i++) {
        if (!fds[i].used) return i;
    }
    return VFS_EMFILE;
}

int vfs_open(const char *path, int flags)
{
    char abs[VFS_PATH_MAX];
    int r = vfs_resolve(path, abs, sizeof abs);
    if (r) return r;
    const char *rel = 0;
    int m = vfs_mount_of(abs, &rel);
    if (m == VFS_MNT_NONE || m == VFS_MNT_BIN) return VFS_ENOENT;

    int fd = alloc_fd();
    if (fd < 0) return fd;

    int writing = (flags & (VFS_O_WRONLY | VFS_O_RDWR)) != 0;
    size_t rlen = strlen(rel);
    if ((m == VFS_MNT_HOME || m == VFS_MNT_TMP || m == VFS_MNT_PI) && (!rlen || rlen > 31))
        return VFS_EINVAL;

    uint32_t sz = 0;
    if (m == VFS_MNT_HOME) {
        if (writing) {
            if (home_wbuf_fd >= 0) return VFS_EMFILE;
            home_wbuf_fd = (int8_t)fd;
            fds[fd].wlen = 0;
            fds[fd].dirty = 1;
            if (!(flags & VFS_O_TRUNC) && ffs_stat(rel, &sz, 0) == FFS_OK) {
                if (sz > HOME_WBUF_SIZE) { home_wbuf_fd = -1; return VFS_ENOSPC; }
                uint32_t got = 0;
                ffs_read(rel, 0, home_wbuf, sz, &got);
                fds[fd].wlen = got;
            }
        } else {
            int sr = ffs_stat(rel, &sz, 0);
            if (sr) return ffs_to_vfs(sr);
        }
    } else if (m == VFS_MNT_TMP) {
        if (writing) {
            if ((flags & VFS_O_TRUNC) || ramfs_stat(rel, &sz) == RAMFS_ENOENT) {
                if (!(flags & VFS_O_CREAT) && ramfs_stat(rel, &sz) == RAMFS_ENOENT)
                    return VFS_ENOENT;
                int wr = ramfs_write(rel, 0, "", 0, 1);
                if (wr) return ram_to_vfs(wr);
                sz = 0;
            }
        } else {
            int sr = ramfs_stat(rel, &sz);
            if (sr) return ram_to_vfs(sr);
        }
    } else if (m == VFS_MNT_PI) {
        if (writing && (flags & VFS_O_TRUNC)) {
            int wr = file_write(rel, 0, "", 0);
            if (wr > 0) return -(200 + wr);
            if (wr) return wr;
        }
    }

    fds[fd].used = 1;
    fds[fd].mnt = (uint8_t)m;
    fds[fd].flags = (uint8_t)flags;
    fds[fd].pos = (flags & VFS_O_APPEND) ? sz : 0;
    memcpy(fds[fd].name, rel, rlen + 1);
    return fd;
}

int vfs_close(int fd)
{
    if (fd < 0 || fd >= VFS_MAX_FDS || !fds[fd].used) return VFS_EBADF;
    int ret = VFS_OK;
    if (fds[fd].mnt == VFS_MNT_HOME && fds[fd].dirty) {
        ret = ffs_to_vfs(ffs_write(fds[fd].name, home_wbuf, fds[fd].wlen));
        if (home_wbuf_fd == fd) home_wbuf_fd = -1;
    }
    if (fd >= 3) memset(&fds[fd], 0, sizeof fds[fd]);
    return ret;
}

int vfs_read(int fd, void *buf, uint32_t len)
{
    if (fd < 0 || fd >= VFS_MAX_FDS || !fds[fd].used) return VFS_EBADF;
    struct vfs_fd *f = &fds[fd];
    uint32_t got = 0;
    int r;

    switch (f->mnt) {
        case VFS_MNT_DEV_NULL:
            return 0;
        case VFS_MNT_DEV_TTY: {
            uint8_t *dst = (uint8_t *)buf;
            if (!len) return 0;
            int k;
            while ((k = kbd_get()) < 0) cpu_idle();
            dst[0] = (uint8_t)k;
            return 1;
        }
        case VFS_MNT_HOME:
            r = ffs_read(f->name, f->pos, buf, len, &got);
            if (r) return ffs_to_vfs(r);
            f->pos += got;
            return (int)got;
        case VFS_MNT_TMP:
            r = ramfs_read(f->name, f->pos, buf, len, &got);
            if (r) return ram_to_vfs(r);
            f->pos += got;
            return (int)got;
        case VFS_MNT_PI:
            r = file_read(f->name, f->pos, buf, len, &got);
            if (r > 0) return -(200 + r);
            if (r) return r;
            f->pos += got;
            return (int)got;
        default:
            return VFS_EBADF;
    }
}

int vfs_write(int fd, const void *buf, uint32_t len)
{
    if (fd < 0 || fd >= VFS_MAX_FDS || !fds[fd].used) return VFS_EBADF;
    struct vfs_fd *f = &fds[fd];
    int r;

    switch (f->mnt) {
        case VFS_MNT_DEV_NULL:
            return (int)len;
        case VFS_MNT_DEV_TTY: {
            const char *s = (const char *)buf;
            for (uint32_t i = 0; i < len; i++) con_putc(s[i]);
            return (int)len;
        }
        case VFS_MNT_HOME:
            if (!f->dirty) return VFS_EBADF;
            if (f->pos > HOME_WBUF_SIZE || len > HOME_WBUF_SIZE - f->pos) return VFS_ENOSPC;
            if (len) memcpy(home_wbuf + f->pos, buf, len);
            f->pos += len;
            if (f->pos > f->wlen) f->wlen = f->pos;
            return (int)len;
        case VFS_MNT_TMP:
            r = ramfs_write(f->name, f->pos, buf, len, 0);
            if (r) return ram_to_vfs(r);
            f->pos += len;
            return (int)len;
        case VFS_MNT_PI:
            r = file_write(f->name, f->pos, buf, len);
            if (r > 0) return -(200 + r);
            if (r) return r;
            f->pos += len;
            return (int)len;
        default:
            return VFS_EBADF;
    }
}

int vfs_lseek(int fd, int32_t off, int whence)
{
    if (fd < 0 || fd >= VFS_MAX_FDS || !fds[fd].used) return VFS_EBADF;
    struct vfs_fd *f = &fds[fd];
    int32_t base = 0;
    if (whence == VFS_SEEK_SET) base = 0;
    else if (whence == VFS_SEEK_CUR) base = (int32_t)f->pos;
    else if (whence == VFS_SEEK_END) {
        uint32_t sz = 0;
        if (f->mnt == VFS_MNT_HOME) {
            if (f->dirty) sz = f->wlen;
            else if (ffs_stat(f->name, &sz, 0) != FFS_OK) return VFS_EIO;
        } else if (f->mnt == VFS_MNT_TMP) {
            if (ramfs_stat(f->name, &sz) != RAMFS_OK) return VFS_EIO;
        } else {
            return VFS_EINVAL;
        }
        base = (int32_t)sz;
    } else {
        return VFS_EINVAL;
    }
    if (base + off < 0) return VFS_EINVAL;
    f->pos = (uint32_t)(base + off);
    return (int)f->pos;
}

int vfs_unlink(const char *path)
{
    char abs[VFS_PATH_MAX];
    int r = vfs_resolve(path, abs, sizeof abs);
    if (r) return r;
    const char *rel = 0;
    int m = vfs_mount_of(abs, &rel);
    if (!*rel) return VFS_EINVAL;
    switch (m) {
        case VFS_MNT_HOME: return ffs_to_vfs(ffs_delete(rel));
        case VFS_MNT_TMP:  return ram_to_vfs(ramfs_delete(rel));
        case VFS_MNT_PI:   return file_delete(rel);
        default:           return VFS_EROFS;
    }
}

int vfs_write_all(const char *path, const void *buf, uint32_t len)
{
    char abs[VFS_PATH_MAX];
    int r = vfs_resolve(path, abs, sizeof abs);
    if (r) return r;
    const char *rel = 0;
    int m = vfs_mount_of(abs, &rel);
    switch (m) {
        case VFS_MNT_HOME:     return ffs_to_vfs(ffs_write(rel, buf, len));
        case VFS_MNT_TMP:      return ram_to_vfs(ramfs_write(rel, 0, buf, len, 1));
        case VFS_MNT_PI:       return file_write(rel, 0, buf, len);
        case VFS_MNT_DEV_NULL: return VFS_OK;
        case VFS_MNT_DEV_TTY: {
            const char *s = (const char *)buf;
            for (uint32_t i = 0; i < len; i++) con_putc(s[i]);
            return VFS_OK;
        }
        default: return VFS_ENOENT;
    }
}

int vfs_set_stdio(int std_fd, int target_fd)
{
    if ((std_fd != 0 && std_fd != 1) || target_fd < 3 || target_fd >= VFS_MAX_FDS || !fds[target_fd].used)
        return VFS_EBADF;
    fds[std_fd] = fds[target_fd];
    if (home_wbuf_fd == target_fd) home_wbuf_fd = (int8_t)std_fd;
    memset(&fds[target_fd], 0, sizeof fds[target_fd]);
    return VFS_OK;
}

void vfs_reset_stdio(void)
{
    for (int i = 0; i < 2; i++) {
        if (fds[i].mnt == VFS_MNT_HOME && fds[i].dirty) {
            ffs_write(fds[i].name, home_wbuf, fds[i].wlen);
            if (home_wbuf_fd == i) home_wbuf_fd = -1;
        }
        memset(&fds[i], 0, sizeof fds[i]);
        fds[i].used = 1;
        fds[i].mnt = VFS_MNT_DEV_TTY;
        fds[i].flags = VFS_O_RDWR;
    }
}
