// SPDX-License-Identifier: GPL-2.0
/*
 * X669C OCP81375 Dual-Channel I2C LED Flash / Torch Driver (5-0063)
 * Reconstructed 1:1 from stock X669C 4.19.191 (ocp81375hwen_high/low pinctrl,
 * regs 0x01/0x03/0x04/0x05/0x06/0x07/0x08, rear CH0={0,0,0} & front CH1={1,0,0})
 */

#include <linux/types.h>
#include <linux/init.h>
#include <linux/module.h>
#include <linux/device.h>
#include <linux/platform_device.h>
#include <linux/hrtimer.h>
#include <linux/ktime.h>
#include <linux/workqueue.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/i2c.h>
#include <linux/slab.h>
#include <linux/delay.h>
#include <linux/pinctrl/consumer.h>

#include "flashlight-core.h"
#include "flashlight-dt.h"

#define OCP81375_NAME        "flashlights-ocp81375"
#define OCP81375_DTNAME      "mediatek,flashlights_ocp81375"
#define OCP81375_DTNAME_I2C  "mediatek,strobe_main"

#define OCP81375_CHANNEL_NUM 2
#define OCP81375_CHANNEL_CH1 0
#define OCP81375_CHANNEL_CH2 1

#define OCP81375_LEVEL_NUM   26
#define OCP81375_LEVEL_TORCH 7
#define OCP81375_HW_TIMEOUT  400 /* ms */

/* OCP81375 / LM3644-compatible I2C Registers (verified 1:1 from stock vmlinux) */
#define OCP81375_REG_ENABLE       0x01
#define OCP81375_REG_IVFM         0x02
#define OCP81375_REG_LED1_FLASH   0x03
#define OCP81375_REG_LED2_FLASH   0x04
#define OCP81375_REG_LED1_TORCH   0x05
#define OCP81375_REG_LED2_TORCH   0x06
#define OCP81375_REG_BOOST_CONF   0x07
#define OCP81375_REG_TIMING_CONF  0x08
#define OCP81375_REG_FLAG1        0x0A
#define OCP81375_REG_FLAG2        0x0B
#define OCP81375_REG_DEVICE_ID    0x0C

#define OCP81375_ENABLE_LED1      0x01
#define OCP81375_ENABLE_LED2      0x02
#define OCP81375_MODE_TORCH       0x08
#define OCP81375_MODE_FLASH       0x0C

static DEFINE_MUTEX(ocp81375_mutex);
static int ocp81375_use_count;
static int ocp81375_level_ch1 = 2;
static int ocp81375_level_ch2 = 2;
static unsigned char ocp81375_reg_enable;

static struct i2c_client *ocp81375_i2c_client;
static struct pinctrl *ocp81375_pinctrl;
static struct pinctrl_state *ocp81375_hwen_high;
static struct pinctrl_state *ocp81375_hwen_low;

static struct hrtimer ocp81375_timer_ch1;
static struct hrtimer ocp81375_timer_ch2;
static unsigned int ocp81375_timeout_ms[OCP81375_CHANNEL_NUM] = {0, 0};
static struct work_struct ocp81375_work_ch1;
static struct work_struct ocp81375_work_ch2;

static struct flashlight_device_id ocp81375_id_table[OCP81375_CHANNEL_NUM] = {
	{0, 0, 0, OCP81375_NAME, OCP81375_CHANNEL_CH1, 1},
	{1, 0, 0, OCP81375_NAME, OCP81375_CHANNEL_CH2, 1},
};

/* Current lookup (mA) and register duty tables (standard 26-step OCP81375/LM3644) */
static const int ocp81375_current[OCP81375_LEVEL_NUM] = {
	24, 46, 70, 93, 116, 140, 163, 198, 245, 304,
	351, 398, 445, 503, 550, 597, 656, 703, 750, 796,
	855, 902, 949, 996, 1054, 1101
};

static const unsigned char ocp81375_torch_level[OCP81375_LEVEL_NUM] = {
	0x08, 0x10, 0x18, 0x20, 0x28, 0x30, 0x38, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00
};

static const unsigned char ocp81375_flash_level[OCP81375_LEVEL_NUM] = {
	0x01, 0x03, 0x05, 0x07, 0x09, 0x0B, 0x0D, 0x10, 0x14, 0x19,
	0x1D, 0x21, 0x25, 0x2A, 0x2E, 0x32, 0x37, 0x3B, 0x3F, 0x43,
	0x48, 0x4C, 0x50, 0x54, 0x59, 0x5D
};

static int ocp81375_pinctrl_set(int state)
{
	int ret = 0;

	if (IS_ERR_OR_NULL(ocp81375_pinctrl))
		return 0;

	if (state) {
		if (!IS_ERR_OR_NULL(ocp81375_hwen_high))
			ret = pinctrl_select_state(ocp81375_pinctrl, ocp81375_hwen_high);
	} else {
		if (!IS_ERR_OR_NULL(ocp81375_hwen_low))
			ret = pinctrl_select_state(ocp81375_pinctrl, ocp81375_hwen_low);
	}
	return ret;
}

static int ocp81375_write_reg(u8 reg, u8 val)
{
	if (!ocp81375_i2c_client)
		return -ENODEV;
	return i2c_smbus_write_byte_data(ocp81375_i2c_client, reg, val);
}

static int ocp81375_read_reg(u8 reg)
{
	if (!ocp81375_i2c_client)
		return -ENODEV;
	return i2c_smbus_read_byte_data(ocp81375_i2c_client, reg);
}

static int ocp81375_is_torch(int level)
{
	return (level >= 0 && level < OCP81375_LEVEL_TORCH);
}

static int ocp81375_verify_level(int level)
{
	if (level < 0)
		return 0;
	if (level >= OCP81375_LEVEL_NUM)
		return OCP81375_LEVEL_NUM - 1;
	return level;
}

static int ocp81375_hw_init(void)
{
	int ret;

	ocp81375_reg_enable = 0;
	ocp81375_pinctrl_set(1);
	udelay(3000);

	ret = ocp81375_write_reg(OCP81375_REG_ENABLE, 0x00);
	if (ret < 0)
		pr_err("ocp81375: init write 0x01 failed (%d)\n", ret);
	ocp81375_write_reg(OCP81375_REG_BOOST_CONF, 0x09);
	ocp81375_write_reg(OCP81375_REG_TIMING_CONF, 0x1F);
	return ret;
}

static int ocp81375_hw_uninit(void)
{
	if (ocp81375_reg_enable != 0) {
		ocp81375_reg_enable = 0;
		ocp81375_write_reg(OCP81375_REG_ENABLE, 0x00);
	}
	ocp81375_pinctrl_set(0);
	return 0;
}

static int ocp81375_enable(int channel)
{
	int level = (channel == OCP81375_CHANNEL_CH1) ?
		ocp81375_level_ch1 : ocp81375_level_ch2;
	/*
	 * X669C hardware wiring (verified live on device):
	 *   CH0 (type=0, Rear/Main) -> OCP81375 LED2 (regs 0x04/0x06, enable bit 0x02)
	 *   CH1 (type=1, Front/Sub) -> OCP81375 LED1 (regs 0x03/0x05, enable bit 0x01)
	 */
	u8 led_bit = (channel == OCP81375_CHANNEL_CH1) ?
		OCP81375_ENABLE_LED2 : OCP81375_ENABLE_LED1;

	if (level < 0)
		level = 2;
	level = ocp81375_verify_level(level);

	/*
	 * Always re-assert HWEN HIGH and re-program boost, timing, and current registers
	 * because pulling HWEN LOW in disable() resets all OCP81375 I2C registers!
	 */
	ocp81375_pinctrl_set(1);
	udelay(2000);
	ocp81375_write_reg(OCP81375_REG_BOOST_CONF, 0x09);
	ocp81375_write_reg(OCP81375_REG_TIMING_CONF, 0x1F);

	if (ocp81375_is_torch(level)) {
		ocp81375_write_reg(
			(channel == OCP81375_CHANNEL_CH1) ? OCP81375_REG_LED2_TORCH : OCP81375_REG_LED1_TORCH,
			ocp81375_torch_level[level]);
		ocp81375_reg_enable = (ocp81375_reg_enable & 0x03) | OCP81375_MODE_TORCH | led_bit;
	} else {
		ocp81375_write_reg(
			(channel == OCP81375_CHANNEL_CH1) ? OCP81375_REG_LED2_FLASH : OCP81375_REG_LED1_FLASH,
			ocp81375_flash_level[level]);
		ocp81375_reg_enable = (ocp81375_reg_enable & 0x03) | OCP81375_MODE_FLASH | led_bit;
	}
	return ocp81375_write_reg(OCP81375_REG_ENABLE, ocp81375_reg_enable);
}

static int ocp81375_disable(int channel)
{
	u8 led_bit = (channel == OCP81375_CHANNEL_CH1) ?
		OCP81375_ENABLE_LED2 : OCP81375_ENABLE_LED1;

	ocp81375_reg_enable &= ~led_bit;
	if ((ocp81375_reg_enable & (OCP81375_ENABLE_LED1 | OCP81375_ENABLE_LED2)) == 0) {
		ocp81375_reg_enable = 0;
		ocp81375_write_reg(OCP81375_REG_ENABLE, 0x00);
		ocp81375_pinctrl_set(0);
	} else {
		ocp81375_write_reg(OCP81375_REG_ENABLE, ocp81375_reg_enable);
	}
	return 0;
}

static int ocp81375_set_level(int channel, int level)
{
	level = ocp81375_verify_level(level);
	ocp81375_pinctrl_set(1);
	udelay(1000);

	if (channel == OCP81375_CHANNEL_CH1) {
		/* CH0 = Rear -> LED2 */
		ocp81375_level_ch1 = level;
		if (ocp81375_is_torch(level)) {
			ocp81375_write_reg(OCP81375_REG_LED2_TORCH, ocp81375_torch_level[level]);
		} else {
			ocp81375_write_reg(OCP81375_REG_LED2_FLASH, ocp81375_flash_level[level]);
		}
	} else if (channel == OCP81375_CHANNEL_CH2) {
		/* CH1 = Front -> LED1 */
		ocp81375_level_ch2 = level;
		if (ocp81375_is_torch(level)) {
			ocp81375_write_reg(OCP81375_REG_LED1_TORCH, ocp81375_torch_level[level]);
		} else {
			ocp81375_write_reg(OCP81375_REG_LED1_FLASH, ocp81375_flash_level[level]);
		}
	} else {
		return -EINVAL;
	}
	return 0;
}

static void ocp81375_work_disable_ch1(struct work_struct *data)
{
	mutex_lock(&ocp81375_mutex);
	ocp81375_disable(OCP81375_CHANNEL_CH1);
	mutex_unlock(&ocp81375_mutex);
}

static void ocp81375_work_disable_ch2(struct work_struct *data)
{
	mutex_lock(&ocp81375_mutex);
	ocp81375_disable(OCP81375_CHANNEL_CH2);
	mutex_unlock(&ocp81375_mutex);
}

static enum hrtimer_restart ocp81375_timer_func_ch1(struct hrtimer *timer)
{
	schedule_work(&ocp81375_work_ch1);
	return HRTIMER_NORESTART;
}

static enum hrtimer_restart ocp81375_timer_func_ch2(struct hrtimer *timer)
{
	schedule_work(&ocp81375_work_ch2);
	return HRTIMER_NORESTART;
}

static int ocp81375_ioctl(unsigned int cmd, unsigned long arg)
{
	struct flashlight_dev_arg *fl_arg = (struct flashlight_dev_arg *)arg;
	int channel;
	ktime_t ktime;
	unsigned int s, ns;

	if (!fl_arg)
		return -EINVAL;

	channel = fl_arg->channel;
	if (channel < 0 || channel >= OCP81375_CHANNEL_NUM)
		return -EINVAL;

	switch (cmd) {
	case FLASH_IOC_SET_TIME_OUT_TIME_MS:
		ocp81375_timeout_ms[channel] = fl_arg->arg;
		break;

	case FLASH_IOC_SET_DUTY:
		mutex_lock(&ocp81375_mutex);
		ocp81375_set_level(channel, fl_arg->arg);
		mutex_unlock(&ocp81375_mutex);
		break;

	case FLASH_IOC_SET_ONOFF:
		mutex_lock(&ocp81375_mutex);
		if (fl_arg->arg == 1) {
			int cur_lvl = (channel == OCP81375_CHANNEL_CH1) ?
				ocp81375_level_ch1 : ocp81375_level_ch2;
			/* Only enforce auto-off hrtimer for high-current FLASH mode, NOT continuous Torch */
			if (ocp81375_timeout_ms[channel] && !ocp81375_is_torch(cur_lvl)) {
				s = ocp81375_timeout_ms[channel] / 1000;
				ns = (ocp81375_timeout_ms[channel] % 1000) * 1000000;
				ktime = ktime_set(s, ns);
				if (channel == OCP81375_CHANNEL_CH1)
					hrtimer_start(&ocp81375_timer_ch1, ktime, HRTIMER_MODE_REL);
				else
					hrtimer_start(&ocp81375_timer_ch2, ktime, HRTIMER_MODE_REL);
			}
			ocp81375_enable(channel);
		} else {
			ocp81375_disable(channel);
			if (channel == OCP81375_CHANNEL_CH1)
				hrtimer_cancel(&ocp81375_timer_ch1);
			else
				hrtimer_cancel(&ocp81375_timer_ch2);
		}
		mutex_unlock(&ocp81375_mutex);
		break;

	case FLASH_IOC_GET_DUTY_NUMBER:
		fl_arg->arg = OCP81375_LEVEL_NUM;
		break;

	case FLASH_IOC_GET_MAX_TORCH_DUTY:
		fl_arg->arg = OCP81375_LEVEL_TORCH - 1;
		break;

	case FLASH_IOC_GET_DUTY_CURRENT:
		fl_arg->arg = ocp81375_current[ocp81375_verify_level(fl_arg->arg)];
		break;

	case FLASH_IOC_GET_HW_TIMEOUT:
		fl_arg->arg = OCP81375_HW_TIMEOUT;
		break;

	case FLASH_IOC_IS_CHARGER_READY:
		fl_arg->arg = 1;
		break;

	case FLASH_IOC_SET_SCENARIO:
		break;

	case FLASH_IOC_GET_HW_FAULT:
	case FLASH_IOC_GET_HW_FAULT2:
		fl_arg->arg = 0;
		break;

	default:
		return -ENOTTY;
	}
	return 0;
}

static int ocp81375_open(void)
{
	return 0;
}

static int ocp81375_release(void)
{
	return 0;
}

static ssize_t ocp81375_strobe_store(struct flashlight_arg arg)
{
	mutex_lock(&ocp81375_mutex);
	ocp81375_hw_init();
	ocp81375_set_level(arg.channel, arg.level);
	if (arg.dur > 0) {
		ocp81375_enable(arg.channel);
		mutex_unlock(&ocp81375_mutex);
		msleep(arg.dur);
		mutex_lock(&ocp81375_mutex);
		ocp81375_disable(arg.channel);
	}
	ocp81375_hw_uninit();
	mutex_unlock(&ocp81375_mutex);
	return 0;
}

static int ocp81375_set_driver(int set)
{
	int ret = 0;

	mutex_lock(&ocp81375_mutex);
	if (set) {
		if (ocp81375_use_count == 0)
			ret = ocp81375_hw_init();
		ocp81375_use_count++;
	} else {
		if (ocp81375_use_count > 0)
			ocp81375_use_count--;
		if (ocp81375_use_count == 0)
			ret = ocp81375_hw_uninit();
	}
	mutex_unlock(&ocp81375_mutex);
	return ret;
}

static struct flashlight_operations ocp81375_ops = {
	.flashlight_open = ocp81375_open,
	.flashlight_release = ocp81375_release,
	.flashlight_ioctl = ocp81375_ioctl,
	.flashlight_strobe_store = ocp81375_strobe_store,
	.flashlight_set_driver = ocp81375_set_driver,
};

static int ocp81375_i2c_probe(struct i2c_client *client, const struct i2c_device_id *id)
{
	int chip_id, i;

	pr_info("ocp81375_i2c_probe start (addr=0x%02x)\n", client->addr);
	if (!i2c_check_functionality(client->adapter, I2C_FUNC_I2C))
		return -ENODEV;

	ocp81375_i2c_client = client;

	INIT_WORK(&ocp81375_work_ch1, ocp81375_work_disable_ch1);
	INIT_WORK(&ocp81375_work_ch2, ocp81375_work_disable_ch2);
	hrtimer_init(&ocp81375_timer_ch1, CLOCK_MONOTONIC, HRTIMER_MODE_REL);
	ocp81375_timer_ch1.function = ocp81375_timer_func_ch1;
	hrtimer_init(&ocp81375_timer_ch2, CLOCK_MONOTONIC, HRTIMER_MODE_REL);
	ocp81375_timer_ch2.function = ocp81375_timer_func_ch2;

	/* Pull HWEN high briefly to verify chip ID then return to low-power standby */
	ocp81375_pinctrl_set(1);
	udelay(3000);
	chip_id = ocp81375_read_reg(OCP81375_REG_DEVICE_ID);
	pr_info("ocp81375: DEVICE_ID(0x0c) = 0x%02x\n", chip_id);
	ocp81375_write_reg(OCP81375_REG_ENABLE, 0x00);
	ocp81375_pinctrl_set(0);

	for (i = 0; i < OCP81375_CHANNEL_NUM; i++) {
		if (flashlight_dev_register_by_device_id(&ocp81375_id_table[i], &ocp81375_ops)) {
			pr_err("ocp81375: failed to register ch %d\n", i);
			return -EFAULT;
		}
	}

	pr_info("ocp81375_i2c_probe done (registered Rear 0/0/0 & Front 1/0/0)\n");
	return 0;
}

static int ocp81375_i2c_remove(struct i2c_client *client)
{
	int i;

	flush_work(&ocp81375_work_ch1);
	flush_work(&ocp81375_work_ch2);
	for (i = 0; i < OCP81375_CHANNEL_NUM; i++)
		flashlight_dev_unregister_by_device_id(&ocp81375_id_table[i]);
	ocp81375_i2c_client = NULL;
	return 0;
}

static void ocp81375_i2c_shutdown(struct i2c_client *client)
{
	ocp81375_hw_uninit();
}

static const struct i2c_device_id ocp81375_i2c_id[] = {
	{OCP81375_NAME, 0},
	{}
};

static const struct of_device_id ocp81375_i2c_of_match[] = {
	{.compatible = OCP81375_DTNAME_I2C},
	{},
};

static struct i2c_driver ocp81375_i2c_driver = {
	.driver = {
		.name = OCP81375_NAME,
		.of_match_table = ocp81375_i2c_of_match,
	},
	.probe = ocp81375_i2c_probe,
	.remove = ocp81375_i2c_remove,
	.shutdown = ocp81375_i2c_shutdown,
	.id_table = ocp81375_i2c_id,
};

static int ocp81375_platform_probe(struct platform_device *pdev)
{
	pr_info("ocp81375_platform_probe start\n");
	ocp81375_pinctrl = devm_pinctrl_get(&pdev->dev);
	if (IS_ERR(ocp81375_pinctrl)) {
		pr_err("ocp81375: failed to get pinctrl (%ld)\n", PTR_ERR(ocp81375_pinctrl));
		ocp81375_pinctrl = NULL;
	} else {
		ocp81375_hwen_high = pinctrl_lookup_state(ocp81375_pinctrl, "ocp81375hwen_high");
		ocp81375_hwen_low = pinctrl_lookup_state(ocp81375_pinctrl, "ocp81375hwen_low");
		if (IS_ERR(ocp81375_hwen_high) || IS_ERR(ocp81375_hwen_low)) {
			pr_err("ocp81375: failed to lookup hwen pinctrl states\n");
			ocp81375_hwen_high = NULL;
			ocp81375_hwen_low = NULL;
		} else {
			pr_info("ocp81375: acquired ocp81375hwen_high/low pinctrl\n");
		}
	}

	if (i2c_add_driver(&ocp81375_i2c_driver)) {
		pr_err("ocp81375: failed to add i2c driver\n");
		return -ENODEV;
	}
	return 0;
}

static int ocp81375_platform_remove(struct platform_device *pdev)
{
	i2c_del_driver(&ocp81375_i2c_driver);
	return 0;
}

static const struct of_device_id ocp81375_of_match[] = {
	{.compatible = OCP81375_DTNAME},
	{},
};

static struct platform_driver ocp81375_platform_driver = {
	.probe = ocp81375_platform_probe,
	.remove = ocp81375_platform_remove,
	.driver = {
		.name = OCP81375_NAME,
		.owner = THIS_MODULE,
		.of_match_table = ocp81375_of_match,
	},
};

static int __init flashlight_ocp81375_init(void)
{
	return platform_driver_register(&ocp81375_platform_driver);
}

static void __exit flashlight_ocp81375_exit(void)
{
	platform_driver_unregister(&ocp81375_platform_driver);
}

module_init(flashlight_ocp81375_init);
module_exit(flashlight_ocp81375_exit);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("X669C OCP81375 Dual-Channel Flashlight Driver");
