// SPDX-License-Identifier: GPL-2.0
/*
 * SuSFS dispatch glue for SukiSU-Nova v3 on kernel 4.19.
 *
 * ksud sends SuSFS commands through reboot(2) with
 * magic1 = KSU_INSTALL_MAGIC1 (0xDEADBEEF) and
 * magic2 = SUSFS_MAGIC (0xFAFAFAFA); the supercall reboot kprobe
 * routes those calls here.
 *
 * The ksud v3 payload layouts (userspace/ksud/src/susfs/abi/types.rs)
 * differ slightly from the kernel-side st_susfs_* structs shipped in
 * the susfs4ksu kernel-4.19 patchset (v1.5.5): ksud payloads append a
 * trailing err field, SusPath has no target_ino, OpenRedirect has no
 * target_ino but has uid_scheme, and SusKstat swaps blocks/blksize.
 * This file translates between the two layouts and writes the result
 * code into the payload err field (126 = not supported, which ksud
 * treats as a no-op success).
 */
#include <linux/errno.h>
#include <linux/fs.h>
#include <linux/mount.h>
#include <linux/namei.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/uaccess.h>
#include <linux/susfs.h>

#include "klog.h" // IWYU pragma: keep
#include "manager/manager_identity.h"
#include "objsec.h"
#include "security.h"
#include "selinux/selinux.h"
#include "selinux/susfs.h"

#define SUSFS_MAGIC 0xFAFAFAFAu
#define SUSFS_ERR_NOT_SUPPORTED 126

extern int path_umount(struct path *path, int flags);

/* ---------------- auth ---------------- */

static bool susfs_caller_allowed(void)
{
	uid_t uid = current_uid().val;

	if (uid == 0)
		return true;
	return ksu_is_manager_appid_valid() &&
	       ksu_get_manager_appid() == uid % KSU_PER_USER_RANGE;
}

static u32 ksu_domain_sid_cached;

bool susfs_is_current_ksu_domain(void)
{
	u32 sid = 0;

	/* CRITICAL FIX (b129): Before SELinux policy loads (!selinux_state.initialized),
	 * Linux 4.19 security_context_to_sid_core() returns 0 with sid=SECINITSID_KERNEL (1).
	 * Caching SECINITSID_KERNEL caused swapper/0 & early PID 1 init to match as KSU domain,
	 * giving /, /dev, /proc, /sys mnt_id >= 100000 (DEFAULT_SUS_MNT_ID) -> hidden from
	 * /proc/self/mountinfo -> AOSP SwitchRoot('/first_stage_ramdisk') lost /proc ->
	 * ReadDefaultFstab() failed -> InitFatalReboot('bootloader') fastboot bounce! */
	if (!selinux_state.initialized)
		return false;
	if (!ksu_domain_sid_cached) {
		if (security_secctx_to_secid(KERNEL_SU_CONTEXT,
					     strlen(KERNEL_SU_CONTEXT),
					     &sid))
			return false;
		if (sid <= SECINITSID_NUM)
			return false;
		ksu_domain_sid_cached = sid;
	}
	return current_sid() == ksu_domain_sid_cached;
}

/* ---------------- helpers required by fs/susfs.c ---------------- */

void ksu_try_umount(const char *mnt, bool check_mnt, int flags, uid_t uid)
{
	struct path path;
	int err;

	(void)uid;
	err = kern_path(mnt, 0, &path);
	if (err)
		return;
	if (check_mnt && path.dentry != path.mnt->mnt_root) {
		path_put(&path);
		return;
	}
	/* NEVER unmount real stock ext4/erofs/f2fs partitions — only KSU overlay/tmpfs! */
	if (check_mnt && path.mnt->mnt_sb && path.mnt->mnt_sb->s_type &&
	    strcmp(path.mnt->mnt_sb->s_type->name, "overlay") != 0 &&
	    strcmp(path.mnt->mnt_sb->s_type->name, "tmpfs") != 0) {
		path_put(&path);
		return;
	}
	/* CRITICAL FIX (b126): path_umount() ALWAYS calls dput()+mntput_no_expire()
	 * internally. Calling path_put(&path) again here caused a kernel double-free
	 * UAF (Oops in security_inode_getattr+0x14) whenever kernel_umount=1! */
	err = path_umount(&path, flags);
	if (err)
		pr_debug("susfs: umount %s failed: %d\n", mnt, err);
}

bool susfs_is_current_zygote_domain(void)
{
	/* Keep disabled in b125 normal build so SusFS v1.5.5 fs/namespace.c does not
	 * reorder Zygote mnt_id / susfs_last_fake_mnt_id (avoids freeze on 4.19 MTK). */
	return false;
}

#ifdef CONFIG_KSU_SUSFS_TRY_UMOUNT
void susfs_try_umount_all(uid_t uid)
{
	susfs_try_umount(uid);
	ksu_try_umount("/system", true, 0, uid);
	ksu_try_umount("/system_ext", true, 0, uid);
	ksu_try_umount("/vendor", true, 0, uid);
	ksu_try_umount("/product", true, 0, uid);
	ksu_try_umount("/odm", true, 0, uid);
	/* loop device: cannot verify dev name, umount if mountpoint */
	ksu_try_umount("/data/adb/modules", false, MNT_DETACH, uid);
	ksu_try_umount("/debug_ramdisk", true, MNT_DETACH, uid);
}
#endif // CONFIG_KSU_SUSFS_TRY_UMOUNT

/* ---------------- ksud payload layouts ---------------- */

#define KSUD_PATHNAME_MAX 256
#define KSUD_VERSION_MAX 16
#define KSUD_FEATURES_MAX 8192
#define KSUD_VARIANT_MAX 16
#define KSUD_CMDLINE_MAX 8192

struct ksud_version {
	char buf[KSUD_VERSION_MAX];
	int err;
};

struct ksud_features {
	char buf[KSUD_FEATURES_MAX];
	int err;
};

struct ksud_variant {
	char buf[KSUD_VARIANT_MAX];
	int err;
};

struct ksud_uname {
	char release[65];
	char version[65];
	int err;
};

struct ksud_log {
	unsigned int enabled;
	int err;
};

struct ksud_sus_path {
	char target_pathname[KSUD_PATHNAME_MAX];
	int err;
};

struct ksud_open_redirect {
	char target_pathname[KSUD_PATHNAME_MAX];
	char redirected_pathname[KSUD_PATHNAME_MAX];
	unsigned int uid_scheme;
	int err;
};

struct ksud_kstat {
	unsigned int is_statically;
	unsigned long long target_ino;
	char target_pathname[KSUD_PATHNAME_MAX];
	unsigned long long spoofed_ino;
	unsigned long long spoofed_dev;
	unsigned int spoofed_nlink;
	unsigned long long spoofed_size;
	long long atime_sec;
	unsigned long long atime_nsec;
	long long mtime_sec;
	unsigned long long mtime_nsec;
	long long ctime_sec;
	unsigned long long ctime_nsec;
	unsigned long long spoofed_blocks;
	long long spoofed_blksize;
	unsigned int flags;
	int err;
};

/* ---------------- helpers ---------------- */

typedef int (*susfs_fn_t)(void __user *);

static int susfs_call_with_kernel_buf(susfs_fn_t fn, void *kbuf)
{
	mm_segment_t old_fs = get_fs();
	int ret;

	set_fs(KERNEL_DS);
	ret = fn((void __user *)kbuf);
	set_fs(old_fs);
	return ret;
}

static int susfs_put_err(void __user *arg, size_t payload_size, int err)
{
	return copy_to_user((char __user *)arg + payload_size - sizeof(int),
			    &err, sizeof(int)) ? -EFAULT : 0;
}

static void susfs_force_nul(char *s, size_t max_len)
{
	s[max_len - 1] = '\0';
}

/* ---------------- dispatch ---------------- */

int ksu_susfs_handle_reboot(unsigned int cmd, void __user *arg)
{
	if (!arg)
		return 0;
	if (!susfs_caller_allowed())
		return 0;

	switch (cmd) {
	case CMD_SUSFS_SHOW_VERSION: {
		struct ksud_version v;

		memset(&v, 0, sizeof(v));
		strncpy(v.buf, SUSFS_VERSION, sizeof(v.buf) - 1);
		v.err = 0;
		if (copy_to_user(arg, &v, sizeof(v)))
			pr_err("susfs: SHOW_VERSION copy_to_user failed\n");
		return 0;
	}
	case CMD_SUSFS_SHOW_VARIANT: {
		struct ksud_variant v;

		memset(&v, 0, sizeof(v));
		strncpy(v.buf, "non-gki", sizeof(v.buf) - 1);
		v.err = 0;
		if (copy_to_user(arg, &v, sizeof(v)))
			pr_err("susfs: SHOW_VARIANT copy_to_user failed\n");
		return 0;
	}
	case CMD_SUSFS_SHOW_ENABLED_FEATURES: {
		struct ksud_features *f = kzalloc(sizeof(*f), GFP_KERNEL);
		size_t len = 0;

		if (!f)
			return 0;
#define SUSFS_APPEND_FEATURE(name) \
		do { \
			if (len < sizeof(f->buf)) \
				len += scnprintf(f->buf + len, sizeof(f->buf) - len, "%s\n", name); \
		} while (0)
#ifdef CONFIG_KSU_SUSFS_SUS_PATH
		SUSFS_APPEND_FEATURE("SUSFS_SUS_PATH");
#endif
#ifdef CONFIG_KSU_SUSFS_SUS_MOUNT
		SUSFS_APPEND_FEATURE("SUSFS_SUS_MOUNT");
#endif
#ifdef CONFIG_KSU_SUSFS_AUTO_ADD_SUS_KSU_DEFAULT_MOUNT
		SUSFS_APPEND_FEATURE("SUSFS_AUTO_ADD_SUS_KSU_DEFAULT_MOUNT");
#endif
#ifdef CONFIG_KSU_SUSFS_AUTO_ADD_SUS_BIND_MOUNT
		SUSFS_APPEND_FEATURE("SUSFS_AUTO_ADD_SUS_BIND_MOUNT");
#endif
#ifdef CONFIG_KSU_SUSFS_SUS_KSTAT
		SUSFS_APPEND_FEATURE("SUSFS_SUS_KSTAT");
#endif
#ifdef CONFIG_KSU_SUSFS_SUS_OVERLAYFS
		SUSFS_APPEND_FEATURE("SUSFS_SUS_OVERLAYFS");
#endif
#ifdef CONFIG_KSU_SUSFS_TRY_UMOUNT
		SUSFS_APPEND_FEATURE("SUSFS_TRY_UMOUNT");
#endif
#ifdef CONFIG_KSU_SUSFS_AUTO_ADD_TRY_UMOUNT_FOR_BIND_MOUNT
		SUSFS_APPEND_FEATURE("SUSFS_AUTO_ADD_TRY_UMOUNT_FOR_BIND_MOUNT");
#endif
#ifdef CONFIG_KSU_SUSFS_SPOOF_UNAME
		SUSFS_APPEND_FEATURE("SUSFS_SPOOF_UNAME");
#endif
#ifdef CONFIG_KSU_SUSFS_ENABLE_LOG
		SUSFS_APPEND_FEATURE("SUSFS_ENABLE_LOG");
#endif
#ifdef CONFIG_KSU_SUSFS_HIDE_KSU_SUSFS_SYMBOLS
		SUSFS_APPEND_FEATURE("SUSFS_HIDE_KSU_SUSFS_SYMBOLS");
#endif
#ifdef CONFIG_KSU_SUSFS_SPOOF_CMDLINE_OR_BOOTCONFIG
		SUSFS_APPEND_FEATURE("SUSFS_SPOOF_CMDLINE_OR_BOOTCONFIG");
#endif
#ifdef CONFIG_KSU_SUSFS_OPEN_REDIRECT
		SUSFS_APPEND_FEATURE("SUSFS_OPEN_REDIRECT");
#endif
#undef SUSFS_APPEND_FEATURE
		f->err = 0;
		if (copy_to_user(arg, f, sizeof(*f)))
			pr_err("susfs: SHOW_ENABLED_FEATURES copy_to_user failed\n");
		kfree(f);
		return 0;
	}
#ifdef CONFIG_KSU_SUSFS_SUS_PATH
	case CMD_SUSFS_ADD_SUS_PATH: {
		struct ksud_sus_path u;
		struct st_susfs_sus_path k;
		int err;

		if (copy_from_user(&u, arg, sizeof(u)))
			return 0;
		memset(&k, 0, sizeof(k));
		susfs_force_nul(u.target_pathname, sizeof(u.target_pathname));
		strncpy(k.target_pathname, u.target_pathname,
			sizeof(k.target_pathname) - 1);
		k.target_ino = 0;
		err = susfs_call_with_kernel_buf(
			(susfs_fn_t)susfs_add_sus_path, &k);
		susfs_put_err(arg, sizeof(u), err);
		return 0;
	}
#endif
#ifdef CONFIG_KSU_SUSFS_SUS_KSTAT
	case CMD_SUSFS_ADD_SUS_KSTAT:
	case CMD_SUSFS_UPDATE_SUS_KSTAT:
	case CMD_SUSFS_ADD_SUS_KSTAT_STATICALLY: {
		struct ksud_kstat u;
		struct st_susfs_sus_kstat k;
		int err;

		if (copy_from_user(&u, arg, sizeof(u)))
			return 0;
		memset(&k, 0, sizeof(k));
		k.is_statically = (int)u.is_statically;
		k.target_ino = (unsigned long)u.target_ino;
		susfs_force_nul(u.target_pathname, sizeof(u.target_pathname));
		strncpy(k.target_pathname, u.target_pathname,
			sizeof(k.target_pathname) - 1);
		k.spoofed_ino = (unsigned long)u.spoofed_ino;
		k.spoofed_dev = (dev_t)u.spoofed_dev;
		k.spoofed_nlink = u.spoofed_nlink;
		k.spoofed_size = (long long)u.spoofed_size;
		k.spoofed_atime_tv_sec = (long)u.atime_sec;
		k.spoofed_atime_tv_nsec = (long)u.atime_nsec;
		k.spoofed_mtime_tv_sec = (long)u.mtime_sec;
		k.spoofed_mtime_tv_nsec = (long)u.mtime_nsec;
		k.spoofed_ctime_tv_sec = (long)u.ctime_sec;
		k.spoofed_ctime_tv_nsec = (long)u.ctime_nsec;
		k.spoofed_blocks = (unsigned long long)u.spoofed_blocks;
		k.spoofed_blksize = (unsigned long)u.spoofed_blksize;
		if (cmd == CMD_SUSFS_UPDATE_SUS_KSTAT)
			err = susfs_call_with_kernel_buf(
				(susfs_fn_t)susfs_update_sus_kstat, &k);
		else
			err = susfs_call_with_kernel_buf(
				(susfs_fn_t)susfs_add_sus_kstat, &k);
		susfs_put_err(arg, sizeof(u), err);
		return 0;
	}
#endif
#ifdef CONFIG_KSU_SUSFS_SPOOF_UNAME
	case CMD_SUSFS_SET_UNAME: {
		struct ksud_uname u;
		struct st_susfs_uname k;
		int err;

		if (copy_from_user(&u, arg, sizeof(u)))
			return 0;
		memset(&k, 0, sizeof(k));
		susfs_force_nul(u.release, sizeof(u.release));
		susfs_force_nul(u.version, sizeof(u.version));
		strncpy(k.release, u.release, sizeof(k.release) - 1);
		strncpy(k.version, u.version, sizeof(k.version) - 1);
		err = susfs_call_with_kernel_buf((susfs_fn_t)susfs_set_uname, &k);
		susfs_put_err(arg, sizeof(u), err);
		return 0;
	}
#endif
#ifdef CONFIG_KSU_SUSFS_ENABLE_LOG
	case CMD_SUSFS_ENABLE_LOG: {
		struct ksud_log u;

		if (copy_from_user(&u, arg, sizeof(u)))
			return 0;
		susfs_set_log(u.enabled != 0);
		u.err = 0;
		if (copy_to_user(arg, &u, sizeof(u)))
			pr_err("susfs: ENABLE_LOG copy_to_user failed\n");
		return 0;
	}
#endif
#ifdef CONFIG_KSU_SUSFS_SPOOF_CMDLINE_OR_BOOTCONFIG
	case CMD_SUSFS_SET_CMDLINE_OR_BOOTCONFIG: {
		int err = susfs_set_cmdline_or_bootconfig((char __user *)arg);

		susfs_put_err(arg, KSUD_CMDLINE_MAX + sizeof(int), err);
		return 0;
	}
#endif
#ifdef CONFIG_KSU_SUSFS_OPEN_REDIRECT
	case CMD_SUSFS_ADD_OPEN_REDIRECT: {
		struct ksud_open_redirect u;
		struct st_susfs_open_redirect k;
		int err;

		if (copy_from_user(&u, arg, sizeof(u)))
			return 0;
		memset(&k, 0, sizeof(k));
		susfs_force_nul(u.target_pathname, sizeof(u.target_pathname));
		susfs_force_nul(u.redirected_pathname,
				sizeof(u.redirected_pathname));
		k.target_ino = 0;
		strncpy(k.target_pathname, u.target_pathname,
			sizeof(k.target_pathname) - 1);
		strncpy(k.redirected_pathname, u.redirected_pathname,
			sizeof(k.redirected_pathname) - 1);
		err = susfs_call_with_kernel_buf(
			(susfs_fn_t)susfs_add_open_redirect, &k);
		susfs_put_err(arg, sizeof(u), err);
		return 0;
	}
#endif
	default:
		/* Unknown or newer commands: leave payload err as-is.
		 * ksud initializes it to ERR_CMD_NOT_SUPPORTED (126),
		 * which it treats as a no-op success. */
		return 0;
	}
}
