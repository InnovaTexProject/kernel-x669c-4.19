/*
 *
 * FocalTech TouchScreen driver.
 *
 * Copyright (c) 2012-2020, Focaltech Ltd. All rights reserved.
 *
 * This software is licensed under the terms of the GNU General Public
 * License version 2, as published by the Free Software Foundation, and
 * may be copied, distributed, and modified under those terms.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 */

/*****************************************************************************
*
* File Name: focaltech_gestrue.c
*
* Author: Focaltech Driver Team
*
* Created: 2016-08-08
*
* Abstract:
*
* Reference:
*
*****************************************************************************/

/*****************************************************************************
* 1.Included header files
*****************************************************************************/
#include "focaltech_core.h"

/******************************************************************************
* Private constant and macro definitions using #define
*****************************************************************************/
#define KEY_GESTURE_U                           KEY_F13
#define KEY_GESTURE_UP                          KEY_F13
#define KEY_GESTURE_DOWN                        KEY_F13
#define KEY_GESTURE_LEFT                        KEY_F13
#define KEY_GESTURE_RIGHT                       KEY_F13
#define KEY_GESTURE_O                           KEY_F13
#define KEY_GESTURE_E                           KEY_F13
#define KEY_GESTURE_M                           KEY_F13
#define KEY_GESTURE_L                           KEY_F13
#define KEY_GESTURE_W                           KEY_F13
#define KEY_GESTURE_S                           KEY_F13
#define KEY_GESTURE_V                           KEY_F13
#define KEY_GESTURE_C                           KEY_F13
#define KEY_GESTURE_Z                           KEY_F13
static unsigned char x669c_gesture_buf[4] = {0xcc, 0x00, 0x00, 0x00};
static unsigned char x669c_gest_pending = 0xcc;
static u32 x669c_gest_mask = 0x1fff;

#define GESTURE_LEFT                            0x20
#define GESTURE_RIGHT                           0x21
#define GESTURE_UP                              0x22
#define GESTURE_DOWN                            0x23
#define GESTURE_DOUBLECLICK                     0x24
#define GESTURE_O                               0x30
#define GESTURE_W                               0x31
#define GESTURE_M                               0x32
#define GESTURE_E                               0x33
#define GESTURE_L                               0x44
#define GESTURE_S                               0x46
#define GESTURE_V                               0x54
#define GESTURE_Z                               0x41
#define GESTURE_C                               0x34

/*****************************************************************************
* Private enumerations, structures and unions using typedef
*****************************************************************************/
/*
* gesture_id    - mean which gesture is recognised
* point_num     - points number of this gesture
* coordinate_x  - All gesture point x coordinate
* coordinate_y  - All gesture point y coordinate
* mode          - gesture enable/disable, need enable by host
*               - 1:enable gesture function(default)  0:disable
* active        - gesture work flag,
*                 always set 1 when suspend, set 0 when resume
*/
struct fts_gesture_st {
    u8 gesture_id;
    u8 point_num;
    u16 coordinate_x[FTS_GESTURE_POINTS_MAX];
    u16 coordinate_y[FTS_GESTURE_POINTS_MAX];
};

/*****************************************************************************
* Static variables
*****************************************************************************/
static struct fts_gesture_st fts_gesture_data;

/*****************************************************************************
* Global variable or extern global variabls/functions
*****************************************************************************/

/*****************************************************************************
* Static function prototypes
*****************************************************************************/
static ssize_t fts_gesture_show(
    struct device *dev, struct device_attribute *attr, char *buf)
{
    int count = 0;
    u8 val = 0;
    struct fts_ts_data *ts_data = dev_get_drvdata(dev);

    mutex_lock(&ts_data->input_dev->mutex);
    fts_read_reg(FTS_REG_GESTURE_EN, &val);
    count = snprintf(buf, PAGE_SIZE, "Gesture Mode:%s\n",
                     ts_data->gesture_support ? "On" : "Off");
    count += snprintf(buf + count, PAGE_SIZE, "Reg(0xD0)=%d\n", val);
    mutex_unlock(&ts_data->input_dev->mutex);

    return count;
}

static ssize_t fts_gesture_store(
    struct device *dev,
    struct device_attribute *attr, const char *buf, size_t count)
{
    struct fts_ts_data *ts_data = dev_get_drvdata(dev);

    mutex_lock(&ts_data->input_dev->mutex);
    if (FTS_SYSFS_ECHO_ON(buf)) {
        FTS_DEBUG("enable gesture");
        ts_data->gesture_support = ENABLE;
    } else if (FTS_SYSFS_ECHO_OFF(buf)) {
        FTS_DEBUG("disable gesture");
        ts_data->gesture_support = DISABLE;
    }
    mutex_unlock(&ts_data->input_dev->mutex);

    return count;
}

static ssize_t fts_gesture_buf_show(
    struct device *dev, struct device_attribute *attr, char *buf)
{
    int count = 0;
    int i = 0;
    struct fts_ts_data *ts_data = dev_get_drvdata(dev);
    struct input_dev *input_dev = ts_data->input_dev;
    struct fts_gesture_st *gesture = &fts_gesture_data;

    mutex_lock(&input_dev->mutex);
    count = snprintf(buf, PAGE_SIZE, "Gesture ID:%d\n", gesture->gesture_id);
    count += snprintf(buf + count, PAGE_SIZE, "Gesture PointNum:%d\n",
                      gesture->point_num);
    count += snprintf(buf + count, PAGE_SIZE, "Gesture Points Buffer:\n");

    /* save point data,max:6 */
    for (i = 0; i < FTS_GESTURE_POINTS_MAX; i++) {
        count += snprintf(buf + count, PAGE_SIZE, "%3d(%4d,%4d) ", i,
                          gesture->coordinate_x[i], gesture->coordinate_y[i]);
        if ((i + 1) % 4 == 0)
            count += snprintf(buf + count, PAGE_SIZE, "\n");
    }
    count += snprintf(buf + count, PAGE_SIZE, "\n");
    mutex_unlock(&input_dev->mutex);

    return count;
}

static ssize_t fts_gesture_buf_store(
    struct device *dev,
    struct device_attribute *attr, const char *buf, size_t count)
{
    return -EPERM;
}

static ssize_t fts_gesture_bm_show(
    struct device *dev, struct device_attribute *attr, char *buf)
{
    int count = 0;
    struct fts_ts_data *ts_data = dev_get_drvdata(dev);

    mutex_lock(&ts_data->input_dev->mutex);
    count = snprintf(buf, PAGE_SIZE, "gesture bmode:%d\n",
                     ts_data->gesture_bmode);
    mutex_unlock(&ts_data->input_dev->mutex);

    return count;
}

static ssize_t fts_gesture_bm_store(
    struct device *dev,
    struct device_attribute *attr, const char *buf, size_t count)
{
    struct fts_ts_data *ts_data = dev_get_drvdata(dev);
    int value = 0xFF;
    int ret = 0;

    mutex_lock(&ts_data->input_dev->mutex);
    ret = sscanf(buf, "%d", &value);
    if (ret == 1) {
        FTS_DEBUG("gesture bmode:%d->%d", ts_data->gesture_bmode, value);
        ts_data->gesture_bmode = value;
    }
    mutex_unlock(&ts_data->input_dev->mutex);

    return count;
}

/* sysfs gesture node
 *   read example: cat  fts_gesture_mode       ---read gesture mode
 *   write example:echo 1 > fts_gesture_mode   --- write gesture mode to 1
 *
 */
static DEVICE_ATTR(fts_gesture_mode, S_IRUGO | S_IWUSR, fts_gesture_show,
                   fts_gesture_store);
/*
 *   read example: cat fts_gesture_buf        --- read gesture buf
 */
static DEVICE_ATTR(fts_gesture_buf, S_IRUGO | S_IWUSR,
                   fts_gesture_buf_show, fts_gesture_buf_store);

static DEVICE_ATTR(fts_gesture_bm, S_IRUGO | S_IWUSR,
                   fts_gesture_bm_show, fts_gesture_bm_store);

static struct attribute *fts_gesture_mode_attrs[] = {
    &dev_attr_fts_gesture_mode.attr,
    &dev_attr_fts_gesture_buf.attr,
    &dev_attr_fts_gesture_bm.attr,
    NULL,
};

static struct attribute_group fts_gesture_group = {
    .attrs = fts_gesture_mode_attrs,
};

static int fts_create_gesture_sysfs(struct device *dev)
{
    int ret = 0;

    ret = sysfs_create_group(&dev->kobj, &fts_gesture_group);
    if (ret) {
        FTS_ERROR("gesture sys node create fail");
        sysfs_remove_group(&dev->kobj, &fts_gesture_group);
        return ret;
    }

    return 0;
}

static void fts_gesture_report(struct input_dev *input_dev, int gesture_id)
{
    int gesture;

    FTS_DEBUG("gesture_id:0x%x", gesture_id);
    switch (gesture_id) {
    case GESTURE_LEFT:
        gesture = KEY_GESTURE_LEFT;
        break;
    case GESTURE_RIGHT:
        gesture = KEY_GESTURE_RIGHT;
        break;
    case GESTURE_UP:
        gesture = KEY_GESTURE_UP;
        break;
    case GESTURE_DOWN:
        gesture = KEY_GESTURE_DOWN;
        break;
    case GESTURE_DOUBLECLICK:
        gesture = KEY_POWER /* InnovaTex DT2W */;
        break;
    case GESTURE_O:
        gesture = KEY_GESTURE_O;
        break;
    case GESTURE_W:
        gesture = KEY_GESTURE_W;
        break;
    case GESTURE_M:
        gesture = KEY_GESTURE_M;
        break;
    case GESTURE_E:
        gesture = KEY_GESTURE_E;
        break;
    case GESTURE_L:
        gesture = KEY_GESTURE_L;
        break;
    case GESTURE_S:
        gesture = KEY_GESTURE_S;
        break;
    case GESTURE_V:
        gesture = KEY_GESTURE_V;
        break;
    case GESTURE_Z:
        gesture = KEY_GESTURE_Z;
        break;
    case  GESTURE_C:
        gesture = KEY_GESTURE_C;
        break;
    default:
        gesture = -1;
        break;
    }
    /* report event key */
    if (gesture != -1) {
        FTS_DEBUG("Gesture Code=%d", gesture);
        input_report_key(input_dev, gesture, 1);
        input_sync(input_dev);
        input_report_key(input_dev, gesture, 0);
        input_sync(input_dev);
    }
}

/*****************************************************************************
* Name: fts_gesture_readdata
* Brief: Read information about gesture: enable flag/gesture points..., if ges-
*        ture enable, save gesture points' information, and report to OS.
*        It will be called this function every intrrupt when FTS_GESTURE_EN = 1
*
*        gesture data length: 1(enable) + 1(reserve) + 2(header) + 6 * 4
* Input: ts_data - global struct data
*        data    - gesture data buffer
* Output:
* Return: 0 - read gesture data successfully, the report data is gesture data
*         1 - tp not in suspend/gesture not enable in TP FW
*         -Exx - error
*****************************************************************************/
int fts_gesture_readdata(struct fts_ts_data *ts_data, u8 *touch_buf)
{
    int ret = 0;
    int i = 0;
    int index = 0;
    u8 buf[FTS_GESTURE_DATA_LEN] = { 0 };
    struct input_dev *input_dev = ts_data->input_dev;
    struct fts_gesture_st *gesture = &fts_gesture_data;

    if (!ts_data->gesture_support) {
        FTS_ERROR("gesture no support");
        return -EINVAL;
    }

    if (ts_data->gesture_bmode == GESTURE_BM_TOUCH) {
        memcpy(buf, touch_buf + FTS_TOUCH_DATA_LEN, FTS_GESTURE_DATA_LEN);
        if (buf[0] != ENABLE) {
            static unsigned long x669c_bm_log_jiffies;
            if (!x669c_bm_log_jiffies || time_after(jiffies, x669c_bm_log_jiffies + 2 * HZ)) {
                x669c_bm_log_jiffies = jiffies;
                FTS_INFO("X669C gesture frame inactive (buf[0]=0x%02x buf[2]=0x%02x)", buf[0], buf[2]);
            }
            return 1;
        }
    } else {
        buf[2] = FTS_REG_GESTURE_OUTPUT_ADDRESS;
        ret = fts_read(&buf[2], 1, &buf[2], FTS_GESTURE_DATA_LEN - 2);
        if (ret < 0) {
            FTS_ERROR("read gesture header data fail");
            return ret;
        }
    }

    /* init variable before read gesture point */
    memset(gesture->coordinate_x, 0, FTS_GESTURE_POINTS_MAX * sizeof(u16));
    memset(gesture->coordinate_y, 0, FTS_GESTURE_POINTS_MAX * sizeof(u16));
    gesture->gesture_id = buf[2];
    if (gesture->gesture_id == 0 && touch_buf) {
        if (touch_buf[FTS_TOUCH_DATA_LEN + 2] != 0)
            gesture->gesture_id = touch_buf[FTS_TOUCH_DATA_LEN + 2];
        else if (buf[0] == GESTURE_DOUBLECLICK)
            gesture->gesture_id = GESTURE_DOUBLECLICK;
    }
    gesture->point_num = buf[3];
    /* 0xff = IC not answering on SPI (standby/reset), not a real gesture */
    if (gesture->gesture_id == 0xff) {
        static unsigned long x669c_ff_log_jiffies;
        if (!x669c_ff_log_jiffies || time_after(jiffies, x669c_ff_log_jiffies + 2 * HZ)) {
            x669c_ff_log_jiffies = jiffies;
            FTS_INFO("X669C spi gesture_id=0xff (IC not ready/standby)");
        }
        return 1;
    }
    if (gesture->gesture_id != 0) {
        unsigned char pcode = 0;
        u32 req_bit = 0;
        switch (gesture->gesture_id) {
        case GESTURE_DOUBLECLICK: pcode = 0xcc; req_bit = BIT(0); break;
        case GESTURE_LEFT:        pcode = 0xbb; req_bit = BIT(1); break;
        case GESTURE_RIGHT:       pcode = 0xaa; req_bit = BIT(2); break;
        case GESTURE_UP:          pcode = 0xba; req_bit = BIT(3); break;
        case GESTURE_DOWN:        pcode = 0xab; req_bit = BIT(4); break;
        case GESTURE_O:           pcode = 'o';  req_bit = BIT(5); break;
        case GESTURE_W:           pcode = 'w';  req_bit = BIT(6); break;
        case GESTURE_M:           pcode = 'm';  req_bit = BIT(7); break;
        case GESTURE_E:           pcode = 'e';  req_bit = BIT(8); break;
        case GESTURE_S:           pcode = 's';  req_bit = BIT(9); break;
        case GESTURE_V:           pcode = 'v';  req_bit = BIT(10); break;
        case GESTURE_Z:           pcode = 'z';  req_bit = BIT(11); break;
        case GESTURE_C:           pcode = 'c';  req_bit = BIT(12); break;
        default: break;
        }
        if (!pcode || (x669c_gest_mask & req_bit) == 0) {
            FTS_INFO("X669C ignore disabled gesture_id=0x%02x (mask=0x%x)", gesture->gesture_id, x669c_gest_mask);
            return 1;
        }
        x669c_gest_pending = pcode;
        x669c_gesture_buf[0] = pcode;
        x669c_gesture_buf[1] = 0;
        x669c_gesture_buf[2] = 0;
        x669c_gesture_buf[3] = 0;
        FTS_INFO("X669C gesture_id=0x%02x -> KEY_F13 (0x%02x)", gesture->gesture_id, pcode);
        pm_wakeup_event(ts_data->dev, 1000);
    }
    FTS_DEBUG("gesture_id=%d, point_num=%d",
              gesture->gesture_id, gesture->point_num);

    /* save point data,max:6 */
    for (i = 0; i < FTS_GESTURE_POINTS_MAX; i++) {
        index = 4 * i + 4;
        gesture->coordinate_x[i] = (u16)(((buf[0 + index] & 0x0F) << 8)
                                         + buf[1 + index]);
        gesture->coordinate_y[i] = (u16)(((buf[2 + index] & 0x0F) << 8)
                                         + buf[3 + index]);
    }

    /* report gesture to OS */
    fts_gesture_report(input_dev, gesture->gesture_id);
    return 0;
}

void fts_gesture_recovery(struct fts_ts_data *ts_data)
{
    if (ts_data->gesture_support && ts_data->suspended) {
        FTS_DEBUG("gesture recovery...");
        fts_write_reg(0xD1, 0xFF);
        fts_write_reg(0xD2, 0xFF);
        fts_write_reg(0xD5, 0xFF);
        fts_write_reg(0xD6, 0xFF);
        fts_write_reg(0xD7, 0xFF);
        fts_write_reg(0xD8, 0xFF);
        fts_write_reg(FTS_REG_GESTURE_EN, ENABLE);
    }
}

int fts_gesture_suspend(struct fts_ts_data *ts_data)
{
    int i = 0;
    u8 state = 0xFF;

    FTS_FUNC_ENTER();
    if (fts_enter_gesture_fw() < 0) {
        FTS_ERROR("X669C fts_enter_gesture_fw fail");
        return -EIO;
    }
    if (enable_irq_wake(ts_data->irq)) {
        FTS_DEBUG("enable_irq_wake(irq:%d) fail", ts_data->irq);
    }

    for (i = 0; i < 5; i++) {
        fts_write_reg(0xD1, 0xFF);
        fts_write_reg(0xD2, 0xFF);
        fts_write_reg(0xD5, 0xFF);
        fts_write_reg(0xD6, 0xFF);
        fts_write_reg(0xD7, 0xFF);
        fts_write_reg(0xD8, 0xFF);
        fts_write_reg(FTS_REG_GESTURE_EN, ENABLE);
        msleep(1);
        fts_read_reg(FTS_REG_GESTURE_EN, &state);
        if (state == ENABLE)
            break;
    }

    if (i >= 5)
        FTS_ERROR("make IC enter into gesture(suspend) fail,state:%x", state);
    else
        FTS_INFO("Enter into gesture(suspend) successfully");

    FTS_FUNC_EXIT();
    return 0;
}

int fts_gesture_resume(struct fts_ts_data *ts_data)
{
    int i = 0;
    u8 state = 0xFF;

    FTS_FUNC_ENTER();
    if (disable_irq_wake(ts_data->irq)) {
        FTS_DEBUG("disable_irq_wake(irq:%d) fail", ts_data->irq);
    }

    for (i = 0; i < 5; i++) {
        fts_write_reg(FTS_REG_GESTURE_EN, DISABLE);
        msleep(1);
        fts_read_reg(FTS_REG_GESTURE_EN, &state);
        if (state == DISABLE)
            break;
    }

    if (i >= 5)
        FTS_ERROR("make IC exit gesture(resume) fail,state:%x", state);
    else
        FTS_INFO("resume from gesture successfully");

    FTS_FUNC_EXIT();
    return 0;
}


#include <linux/proc_fs.h>
#include <linux/ioctl.h>
int x669c_fts_gesture_enabled = 1;
EXPORT_SYMBOL(x669c_fts_gesture_enabled);
static struct proc_dir_entry *x669c_gest_func_proc;
static struct proc_dir_entry *x669c_gest_state_proc;

static ssize_t x669c_gest_read(struct file *f, char __user *buf, size_t count, loff_t *pos)
{
	char tmp[8];
	unsigned char code = x669c_gest_pending;
	int len;
	if (code == 0xcc)
		code = 0x66; /* 'f' expected by KeyguardGestureService$a for DT2W */
	if (code)
		len = scnprintf(tmp, sizeof(tmp), "%c\n", code);
	else
		len = scnprintf(tmp, sizeof(tmp), "0\n");
	return simple_read_from_buffer(buf, count, pos, tmp, len);
}

static ssize_t x669c_gest_write(struct file *f, const char __user *buf, size_t count, loff_t *pos)
{
	char kbuf[64];
	size_t n = min(count, sizeof(kbuf) - 1);
	static const struct { const char *tok; u32 bit; } map[] = {
		{ "cc", BIT(0) }, { "bb", BIT(1) }, { "aa", BIT(2) },
		{ "ba", BIT(3) }, { "ab", BIT(4) },
		{ "oo", BIT(5) }, { "o0", BIT(5) },
		{ "ww", BIT(6) }, { "w0", BIT(6) },
		{ "mm", BIT(7) }, { "m0", BIT(7) },
		{ "ee", BIT(8) }, { "e0", BIT(8) },
		{ "ss", BIT(9) }, { "s0", BIT(9) },
		{ "vv", BIT(10) }, { "v0", BIT(10) },
		{ "zz", BIT(11) }, { "z0", BIT(11) },
		{ "ii", BIT(12) }, { "c0", BIT(12) },
	};
	int i;
	if (copy_from_user(kbuf, buf, n))
		return -EFAULT;
	kbuf[n] = '\0';
	pr_info("[FTS_TS] x669c gesture proc write: '%s'\n", kbuf);
	if (strstr(kbuf, "al2"))
		x669c_gest_mask &= BIT(0); /* Keep DT2W intact when MicroIntelligence resets all letters first */
	if (strstr(kbuf, "al1"))
		x669c_gest_mask |= 0x1ffe;
	for (i = 0; i < ARRAY_SIZE(map); i++) {
		char on_tok[4], off_tok[4];
		snprintf(on_tok, sizeof(on_tok), "%s1", map[i].tok);
		snprintf(off_tok, sizeof(off_tok), "%s2", map[i].tok);
		if (strstr(kbuf, on_tok))
			x669c_gest_mask |= map[i].bit;
		if (strstr(kbuf, off_tok))
			x669c_gest_mask &= ~map[i].bit;
	}
	if (strstr(kbuf, "cc:1") || strstr(kbuf, "all:1") || strstr(kbuf, "on") || (n == 1 && kbuf[0] == '1'))
		x669c_gest_mask |= BIT(0);
	else if (strstr(kbuf, "cc:0") || strstr(kbuf, "all:0") || strstr(kbuf, "off") || (n == 1 && kbuf[0] == '0'))
		x669c_gest_mask = 0;
	x669c_fts_gesture_enabled = (x669c_gest_mask != 0) ? 1 : 0;
	if (fts_data)
		fts_data->gesture_support = x669c_fts_gesture_enabled ? ENABLE : DISABLE;
	return count;
}

static long x669c_gest_ioctl(struct file *f, unsigned int cmd, unsigned long arg)
{
	unsigned int nr = _IOC_NR(cmd);
	if (_IOC_TYPE(cmd) != 'G')
		return -ENOTTY;
	switch (nr) {
	case 1: /* ENABLE_GESTURE_TOTALLY */
	case 3: /* ENABLE_GESTURE_PARTLY */
		x669c_gest_mask |= BIT(0);
		x669c_fts_gesture_enabled = 1;
		if (fts_data) fts_data->gesture_support = ENABLE;
		return 0;
	case 2: /* DISABLE_GESTURE_TOTALLY */
	case 4: /* DISABLE_GESTURE_PARTLY */
		x669c_gest_mask = 0;
		x669c_fts_gesture_enabled = 0;
		if (fts_data) fts_data->gesture_support = DISABLE;
		return 0;
	case 5: /* ERASE_GESTURE_DATA */
		x669c_gest_pending = 0;
		memset(x669c_gesture_buf, 0, sizeof(x669c_gesture_buf));
		return 0;
	case 6: /* OBTAIN_GESTURE_DATA */
		if (copy_to_user((void __user *)arg, x669c_gesture_buf, sizeof(x669c_gesture_buf)))
			return -EFAULT;
		return 0;
	default:
		return 0;
	}
}

static const struct file_operations x669c_gest_fops = {
	.owner = THIS_MODULE,
	.read = x669c_gest_read,
	.write = x669c_gest_write,
	.unlocked_ioctl = x669c_gest_ioctl,
	.compat_ioctl = x669c_gest_ioctl,
};

int fts_gesture_init(struct fts_ts_data *ts_data)
{
    struct input_dev *input_dev = ts_data->input_dev;

    FTS_FUNC_ENTER();
    input_set_capability(input_dev, EV_KEY, KEY_POWER);
    input_set_capability(input_dev, EV_KEY, KEY_GESTURE_U);
    input_set_capability(input_dev, EV_KEY, KEY_GESTURE_UP);
    input_set_capability(input_dev, EV_KEY, KEY_GESTURE_DOWN);
    input_set_capability(input_dev, EV_KEY, KEY_GESTURE_LEFT);
    input_set_capability(input_dev, EV_KEY, KEY_GESTURE_RIGHT);
    input_set_capability(input_dev, EV_KEY, KEY_GESTURE_O);
    input_set_capability(input_dev, EV_KEY, KEY_GESTURE_E);
    input_set_capability(input_dev, EV_KEY, KEY_GESTURE_M);
    input_set_capability(input_dev, EV_KEY, KEY_GESTURE_L);
    input_set_capability(input_dev, EV_KEY, KEY_GESTURE_W);
    input_set_capability(input_dev, EV_KEY, KEY_GESTURE_S);
    input_set_capability(input_dev, EV_KEY, KEY_GESTURE_V);
    input_set_capability(input_dev, EV_KEY, KEY_GESTURE_Z);
    input_set_capability(input_dev, EV_KEY, KEY_GESTURE_C);

    __set_bit(KEY_GESTURE_RIGHT, input_dev->keybit);
    __set_bit(KEY_GESTURE_LEFT, input_dev->keybit);
    __set_bit(KEY_GESTURE_UP, input_dev->keybit);
    __set_bit(KEY_GESTURE_DOWN, input_dev->keybit);
    __set_bit(KEY_GESTURE_U, input_dev->keybit);
    __set_bit(KEY_GESTURE_O, input_dev->keybit);
    __set_bit(KEY_GESTURE_E, input_dev->keybit);
    __set_bit(KEY_GESTURE_M, input_dev->keybit);
    __set_bit(KEY_GESTURE_W, input_dev->keybit);
    __set_bit(KEY_GESTURE_L, input_dev->keybit);
    __set_bit(KEY_GESTURE_S, input_dev->keybit);
    __set_bit(KEY_GESTURE_V, input_dev->keybit);
    __set_bit(KEY_GESTURE_C, input_dev->keybit);
    __set_bit(KEY_GESTURE_Z, input_dev->keybit);

    fts_create_gesture_sysfs(ts_data->dev);
    ts_data->gesture_support = x669c_fts_gesture_enabled ? ENABLE : DISABLE;
    x669c_gest_func_proc = proc_create("gesture_function", 0666, NULL, &x669c_gest_fops);
    x669c_gest_state_proc = proc_create("gesture_state", 0666, NULL, &x669c_gest_fops);

    memset(&fts_gesture_data, 0, sizeof(struct fts_gesture_st));
    ts_data->gesture_bmode = GESTURE_BM_REG;
    ts_data->gesture_support = FTS_GESTURE_EN;

    if ((ts_data->ic_info.ids.type <= 0x25)
        || (ts_data->ic_info.ids.type == 0x28)
        || (ts_data->ic_info.ids.type == 0x87)
        || (ts_data->ic_info.ids.type == 0x88)) {
        FTS_INFO("ic type:0x%02x,GESTURE_BM_TOUCH", ts_data->ic_info.ids.type);
        ts_data->touch_size += FTS_GESTURE_DATA_LEN;
        ts_data->gesture_bmode = GESTURE_BM_TOUCH;
    }

    FTS_FUNC_EXIT();
    return 0;
}

int fts_gesture_exit(struct fts_ts_data *ts_data)
{
    FTS_FUNC_ENTER();
    sysfs_remove_group(&ts_data->dev->kobj, &fts_gesture_group);
    FTS_FUNC_EXIT();
    return 0;
}
