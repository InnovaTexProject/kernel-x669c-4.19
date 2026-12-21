#ifndef __KSU_H_SEL_SUSFS
#define __KSU_H_SEL_SUSFS

#include <linux/types.h>

int ksu_susfs_handle_reboot(unsigned int cmd, void __user *arg);

#endif // __KSU_H_SEL_SUSFS
