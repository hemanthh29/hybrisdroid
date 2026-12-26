/*
 * hybrisdroid-zygote-exec.c
 * Minimal zero-dependency static ARM64 launcher for Android 14 zygote64 under
 * droid-hal-init. Closes any inherited FIFO/pipe FD (fd > 2) leaked by
 * droid-hal-init — Android 14's Zygote FileDescriptorTable::Create() aborts
 * if any open FD is S_ISFIFO when forking system_server.
 *
 * Build:
 *   clang --target=aarch64-linux-gnu -nostdlib -static -O2 -ffreestanding \
 *         -Wl,-e,_start -o hybrisdroid-zygote-exec hybrisdroid-zygote-exec.c
 */

#define SYS_close      57
#define SYS_fstat      80
#define SYS_exit_group 94
#define SYS_execve     221

#define S_IFMT   0170000
#define S_IFIFO  0010000

struct stat_arm64 {
    unsigned long st_dev;
    unsigned long st_ino;
    unsigned int  st_mode;
    unsigned int  st_nlink;
    unsigned int  st_uid;
    unsigned int  st_gid;
    unsigned long st_rdev;
    unsigned long __pad1;
    long          st_size;
    int           st_blksize;
    int           __pad2;
    long          st_blocks;
    long          st_atime;
    unsigned long st_atime_nsec;
    long          st_mtime;
    unsigned long st_mtime_nsec;
    long          st_ctime;
    unsigned long st_ctime_nsec;
    unsigned int  __unused[2];
};

static inline long sc3(long n, long a, long b, long c) {
    register long x8 __asm__("x8") = n;
    register long x0 __asm__("x0") = a;
    register long x1 __asm__("x1") = b;
    register long x2 __asm__("x2") = c;
    __asm__ volatile("svc #0"
                     : "+r"(x0)
                     : "r"(x8), "r"(x1), "r"(x2)
                     : "memory");
    return x0;
}

static inline long sc1(long n, long a) {
    return sc3(n, a, 0, 0);
}

void _start_c(long *sp) {
    long argc = sp[0];
    char **envp = (char **)(sp + argc + 2);

    /* Close any inherited FIFO/pipe FD above stderr */
    for (int fd = 3; fd < 1024; fd++) {
        struct stat_arm64 st;
        if (sc3(SYS_fstat, fd, (long)&st, 0) == 0) {
            if ((st.st_mode & S_IFMT) == S_IFIFO) {
                sc1(SYS_close, fd);
            }
        }
    }

    static char path[] = "/system/bin/app_process64";
    static char a1[]   = "-Xzygote";
    static char a2[]   = "/system/bin";
    static char a3[]   = "--zygote";
    static char a4[]   = "--start-system-server";
    static char a5[]   = "--socket-name=zygote";
    char *argv[] = { path, a1, a2, a3, a4, a5, 0 };

    sc3(SYS_execve, (long)path, (long)argv, (long)envp);
    sc1(SYS_exit_group, 127);
}

__asm__(
    ".global _start\n"
    ".type _start, %function\n"
    "_start:\n"
    "    mov x0, sp\n"
    "    and sp, x0, #-16\n"
    "    bl _start_c\n"
);
