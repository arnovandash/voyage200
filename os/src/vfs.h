/* Virtual File System (VFS) and POSIX-like file descriptors.
 *
 * Mounts:
 *   /home/<name>    on-device NOR flash FS (flashfs, persistent)
 *   /tmp/<name>     small RAMFS (4 x 1 KB)
 *   /mnt/pi/<name>  Pwntatske Pi Zero 2 W via V2L (file.c)
 *   /dev/tty        console output + keyboard input
 *   /dev/null       discard writes, EOF on reads
 *   /bin            virtual read-only directory of built-in commands
 */
#pragma once
#include <stdint.h>
#include <stddef.h>

#define VFS_MAX_FDS  16
#define VFS_PATH_MAX 64

#define VFS_O_RDONLY  0
#define VFS_O_WRONLY  1
#define VFS_O_RDWR    2
#define VFS_O_CREAT   4
#define VFS_O_TRUNC   8
#define VFS_O_APPEND 16

#define VFS_SEEK_SET  0
#define VFS_SEEK_CUR  1
#define VFS_SEEK_END  2

/* Negative VFS errors (V2L positive status errors may pass through on /mnt/pi). */
enum {
    VFS_OK     =  0,
    VFS_EIO    = -10,
    VFS_ENOENT = -11,
    VFS_EINVAL = -12,
    VFS_ENOSPC = -13,
    VFS_EBADF  = -14,
    VFS_EMFILE = -15,
    VFS_EROFS  = -16,
};

enum {
    VFS_MNT_NONE = 0,
    VFS_MNT_HOME,
    VFS_MNT_TMP,
    VFS_MNT_PI,
    VFS_MNT_DEV_TTY,
    VFS_MNT_DEV_NULL,
    VFS_MNT_BIN,
};

void vfs_init(void);
const char *vfs_getcwd(void);
int vfs_chdir(const char *path);

/* Resolve path against cwd into out (max bytes). Returns 0 or VFS_EINVAL. */
int vfs_resolve(const char *path, char *out, size_t max);

/* Split an absolute resolved path into mount type and relative name. */
int vfs_mount_of(const char *abs_path, const char **rel_name);

int vfs_open(const char *path, int flags);
int vfs_close(int fd);
int vfs_read(int fd, void *buf, uint32_t len);
int vfs_write(int fd, const void *buf, uint32_t len);
int vfs_lseek(int fd, int32_t off, int whence);
int vfs_unlink(const char *path);

/* Direct whole-file write (handles large files on /home without the 2 KB FD buffer). */
int vfs_write_all(const char *path, const void *buf, uint32_t len);

/* Redirect fd 0 (stdin) or fd 1 (stdout) to an open target_fd (moves descriptor),
 * and restore default /dev/tty bindings after a command or pipeline finishes. */
int vfs_set_stdio(int std_fd, int target_fd);
void vfs_reset_stdio(void);
