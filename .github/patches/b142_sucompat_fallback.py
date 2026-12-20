#!/usr/bin/env python3
"""b142: pulihkan fallback su -> /system/bin/sh di SukiSU-Nova v3.0.0 sucompat.c.

Dihapus upstream di e1fdd39 (PR #3521): sekarang execve("su") selalu execveat
/data/adb/ksud, dan newfstatat/faccessat("su") hanya di-map kalau ksud ada.
Setelah factory reset /data/adb kosong -> su tidak punya tujuan -> Manager
(com.sukisu.nova) tidak bisa dapat root shell untuk `ksud install` yang
menulis /data/adb/ksud. Patch ini mengembalikan bootstrap lama: kalau ksud
belum ada, su diarahkan ke /system/bin/sh dengan kredensial root.

Dijalankan dari root kernel (setelah Integrate SukiSU-Nova v3.0.0).
Idempotent: kalau sudah terpasang, keluar sukses.
"""
from pathlib import Path

sc = Path("drivers/kernelsu/feature/sucompat.c")
t = sc.read_text()

if "execve su->sh (ksud missing)" in t and "sh_user_path" in t:
    print("[SKIP] b142 sucompat fallback already present")
    raise SystemExit(0)

# 1) helper sh_user_path()
anchor_sh = "static char __user *empty_user_path(void)"
assert anchor_sh in t, "empty_user_path anchor not found in sucompat.c"
sh_helper = (
    "static char __user *sh_user_path(void)\n"
    "{\n"
    "    static const char sh_path[] = SH_PATH;\n"
    "\n"
    "    return userspace_stack_buffer(sh_path, sizeof(sh_path));\n"
    "}\n"
    "\n"
)
t = t.replace(anchor_sh, sh_helper + anchor_sh, 1)

# 2) faccessat/newfstatat: kalau ksud belum ada, laporkan su via /system/bin/sh
old_vars = (
    "    const char __user **filename_user, *orig_filename;\n"
    "    long ret;\n"
    "    const struct cred *old_cred;\n"
)
assert t.count(old_vars) == 2, f"vars anchor count={t.count(old_vars)}"
new_vars = (
    "    const char __user **filename_user, *orig_filename, *sh_path_user;\n"
    "    long ret;\n"
    "    const struct cred *old_cred;\n"
)
t = t.replace(old_vars, new_vars, 2)

for tag, label in (("faccessat", "do_orig_facessat"), ("newfstatat", "do_orig_stat")):
    old_else = (
        "        } else {\n"
        "            revert_creds(old_cred);\n"
        "        }\n"
        "    }\n"
        "\n"
        f"{label}:"
    )
    assert old_else in t, f"{tag} else anchor not found"
    new_else = (
        "        } else {\n"
        "            /* ksud belum terpasang (fresh wipe): arahkan su ke /system/bin/sh */\n"
        "            sh_path_user = sh_user_path();\n"
        "            if (sh_path_user) {\n"
        f'                pr_info("{tag} su->sh (ksud missing)!\\n");\n'
        "                orig_filename = *filename_user;\n"
        "                *filename_user = sh_path_user;\n"
        "                ret = ksu_syscall_table[orig_nr](regs);\n"
        "                revert_creds(old_cred);\n"
        "                *filename_user = orig_filename;\n"
        "                return ret;\n"
        "            }\n"
        "            revert_creds(old_cred);\n"
        "        }\n"
        "    }\n"
        "\n"
        f"{label}:"
    )
    t = t.replace(old_else, new_else, 1)

# 3) execve/execveat: kalau ksud belum ada, exec /system/bin/sh sebagai root
old_decl = "    struct file *ksud_file;\n    const struct cred *old_cred;\n"
assert old_decl in t, "execve decl anchor not found"
t = t.replace(
    old_decl,
    "    struct file *ksud_file;\n    const struct cred *old_cred;\n    bool ksud_present;\n",
    1,
)

anchor_ex = '    pr_info("sys_execve su found\\n");\n'
assert anchor_ex in t, "execve anchor not found in sucompat.c"
fallback = (
    "\n"
    "    /*\n"
    "     * ksud belum terpasang (mis. setelah factory reset): jalankan\n"
    "     * /system/bin/sh dengan kredensial root supaya Manager bisa\n"
    "     * menulis /data/adb/ksud sendiri tanpa flash kernel lain dulu.\n"
    "     */\n"
    "    old_cred = override_creds(ksu_cred);\n"
    "    ksud_present = is_ksud_exists();\n"
    "    revert_creds(old_cred);\n"
    "    if (unlikely(!ksud_present)) {\n"
    "        const char __user *orig_fn = *filename_user;\n"
    "        const char __user *sh_path_user = sh_user_path();\n"
    "\n"
    "        pending_sucompat = ksu_sulog_capture_sucompat(orig_fn, argv_user, GFP_KERNEL);\n"
    "        if (!sh_path_user) {\n"
    "            ksu_sulog_emit_pending(pending_sucompat, -ENOMEM, GFP_KERNEL);\n"
    "            goto do_orig_execve;\n"
    "        }\n"
    '        pr_info("execve su->sh (ksud missing)\\n");\n'
    "        ret = escape_with_root_profile();\n"
    "        if (ret) {\n"
    '            pr_err("escape_with_root_profile failed: %ld\\n", ret);\n'
    "            ksu_sulog_emit_pending(pending_sucompat, ret, GFP_KERNEL);\n"
    "            goto do_orig_execve;\n"
    "        }\n"
    "        *filename_user = sh_path_user;\n"
    "        ret = ksu_syscall_table[orig_nr](regs);\n"
    "        *filename_user = orig_fn;\n"
    "        ksu_sulog_emit_pending(pending_sucompat, ret, GFP_KERNEL);\n"
    "        if (ret >= 0) {\n"
    "            int sh_fd = ksu_install_su_fd();\n"
    "            if (sh_fd < 0)\n"
    '                pr_warn("install su session fd failed: %d\\n", sh_fd);\n'
    "        }\n"
    "        return ret;\n"
    "    }\n"
)
t = t.replace(anchor_ex, anchor_ex + fallback, 1)

# -ENOMEM butuh errno.h (4.19: <linux/errno.h> tersedia lewat util.h, eksplisit aman)
if "#include <linux/errno.h>" not in t:
    inc = "#include <linux/err.h>"
    if inc in t:
        t = t.replace(inc, inc + "\n#include <linux/errno.h>", 1)
    else:
        t = "#include <linux/errno.h>\n" + t

sc.write_text(t)
print("[OK] b142: fallback sucompat su->sh dipulihkan (bootstrap ksud setelah wipe)")
