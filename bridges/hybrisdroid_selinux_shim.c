/*
 * hybrisdroid_selinux_shim.c
 * Minimal LD_PRELOAD shim for Android 14 zygote64/system_server inside LXC.
 * Returns the expected security.selinux xattr for ClatCoordinator's bpf/clatd
 * self-checks when SELinux is disabled inside the isolated container.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>

static ssize_t return_ctx(const char* ctx, void* value, size_t size) {
    size_t len = strlen(ctx) + 1;
    if (size == 0) return (ssize_t)len;
    if (size < len) {
        errno = ERANGE;
        return -1;
    }
    memcpy(value, ctx, len);
    return (ssize_t)len;
}

ssize_t lgetxattr(const char* path, const char* name, void* value, size_t size) {
    static ssize_t (*real_lgetxattr)(const char*, const char*, void*, size_t) = NULL;
    if (!real_lgetxattr) {
        real_lgetxattr = (ssize_t (*)(const char*, const char*, void*, size_t))
            dlsym(RTLD_NEXT, "lgetxattr");
    }

    if (path && name && strcmp(name, "security.selinux") == 0) {
        if (strcmp(path, "/sys/fs/bpf") == 0) {
            return return_ctx("u:object_r:fs_bpf:s0", value, size);
        }
        if (strncmp(path, "/sys/fs/bpf/net_shared", 22) == 0) {
            return return_ctx("u:object_r:fs_bpf_net_shared:s0", value, size);
        }
        if (strncmp(path, "/sys/fs/bpf/netd_shared", 23) == 0) {
            return return_ctx("u:object_r:fs_bpf_netd_shared:s0", value, size);
        }
        if (strcmp(path, "/apex/com.android.tethering/bin/for-system") == 0) {
            return return_ctx("u:object_r:system_file:s0", value, size);
        }
        if (strcmp(path, "/apex/com.android.tethering/bin/for-system/clatd") == 0) {
            return return_ctx("u:object_r:clatd_exec:s0", value, size);
        }
    }

    return real_lgetxattr ? real_lgetxattr(path, name, value, size) : -1;
}

int selinux_android_restorecon(const char* file, unsigned int flags) {
    (void)file;
    (void)flags;
    return 0;
}

int selinux_android_restorecon_pkgdir(const char* pkgdir, const char* seinfo,
                                      unsigned int uid, unsigned int flags) {
    (void)pkgdir;
    (void)seinfo;
    (void)uid;
    (void)flags;
    return 0;
}

int getfilecon(const char* path, char** con) {
    (void)path;
    if (!con) return -1;
    *con = strdup("u:object_r:staging_data_file:s0");
    return *con ? (int)strlen(*con) + 1 : -1;
}

int lgetfilecon(const char* path, char** con) {
    return getfilecon(path, con);
}

static int g_fake_keystore_sehandle = 1;

void* selinux_android_keystore2_key_context_handle(void) {
    return &g_fake_keystore_sehandle;
}

int selabel_lookup(void* rec, char** con, const char* key, int type) {
    (void)rec;
    (void)key;
    (void)type;
    if (!con) return -1;
    *con = strdup("u:object_r:default_android_keystore_key:s0");
    return *con ? 0 : -1;
}

int selabel_lookup_raw(void* rec, char** con, const char* key, int type) {
    return selabel_lookup(rec, con, key, type);
}

void selabel_close(void* rec) {
    (void)rec;
}

int selinux_check_access(const char* scon, const char* tcon, const char* tclass,
                         const char* perm, void* auditdata) {
    (void)scon;
    (void)tcon;
    (void)tclass;
    (void)perm;
    (void)auditdata;
    return 0;
}

int security_check_context(const char* con) {
    (void)con;
    return 0;
}

void freecon(char* con) {
    free(con);
}

int is_selinux_enabled(void) {
    return 0;
}
