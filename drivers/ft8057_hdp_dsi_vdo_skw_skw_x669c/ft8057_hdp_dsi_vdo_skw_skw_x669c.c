/*
 * InnovaTex X669C Display Driver: ft8057_hdp_dsi_vdo_skw_skw_x669c
 * Target: Infinix HOT 30i (X669C, MediaTek MT6765, 720x1612 90Hz FocalTech FT8057 DSI Video)
 * Timings extracted directly from stock X669C kernel Image (lcm_get_params @ 0x7cee70).
 */

#define LOG_TAG "LCM"

#ifndef BUILD_LK
#include <linux/string.h>
#include <linux/kernel.h>
#include <linux/export.h>
#endif

int lcd_ic_ft8057 = 1;
EXPORT_SYMBOL(lcd_ic_ft8057);

#include "lcm_drv.h"
#include "lcm_define.h"
#include "disp_dts_gpio.h"

#define FRAME_WIDTH		(720)
#define FRAME_HEIGHT		(1612)
#define PHYSICAL_WIDTH		(69)
#define PHYSICAL_HEIGHT		(158)

#define REGFLAG_DELAY		0xFFFC
#define REGFLAG_UDELAY		0xFFFB
#define REGFLAG_END_OF_TABLE	0xFFFD

static struct LCM_UTIL_FUNCS lcm_util;

#define SET_RESET_PIN(v)	(lcm_util.set_reset_pin((v)))
#define MDELAY(n)		(lcm_util.mdelay(n))
#define UDELAY(n)		(lcm_util.udelay(n))
#define dsi_set_cmdq_V2(cmd, count, ppara, force_update) \
	lcm_util.dsi_set_cmdq_V2(cmd, count, ppara, force_update)

struct LCM_setting_table {
	unsigned int cmd;
	unsigned char count;
	unsigned char para_list[64];
};

static struct LCM_setting_table lcm_init_setting[] = {
	{0x11, 1, {0x00}},
	{REGFLAG_DELAY, 120, {}},
	{0x29, 1, {0x00}},
	{REGFLAG_DELAY, 20, {}},
	{REGFLAG_END_OF_TABLE, 0x00, {}}
};

static struct LCM_setting_table lcm_suspend_setting[] = {
	{0x28, 1, {0x00}},
	{REGFLAG_DELAY, 20, {}},
	{0x10, 1, {0x00}},
	{REGFLAG_DELAY, 120, {}},
	{REGFLAG_END_OF_TABLE, 0x00, {}}
};

static void push_table(struct LCM_setting_table *table, unsigned int count,
		       unsigned char force_update)
{
	unsigned int i;

	for (i = 0; i < count; i++) {
		unsigned int cmd = table[i].cmd;

		switch (cmd) {
		case REGFLAG_DELAY:
			MDELAY(table[i].count);
			break;
		case REGFLAG_UDELAY:
			UDELAY(table[i].count);
			break;
		case REGFLAG_END_OF_TABLE:
			return;
		default:
			dsi_set_cmdq_V2(cmd, table[i].count,
					table[i].para_list, force_update);
			break;
		}
	}
}

static void lcm_set_util_funcs(const struct LCM_UTIL_FUNCS *util)
{
	memcpy(&lcm_util, util, sizeof(struct LCM_UTIL_FUNCS));
}

static void lcm_get_params(struct LCM_PARAMS *params)
{
	memset(params, 0, sizeof(struct LCM_PARAMS));

	params->type = LCM_TYPE_DSI;
	params->lcm_if = LCM_INTERFACE_DSI0;
	params->lcm_cmd_if = LCM_INTERFACE_DSI0;
	params->width = FRAME_WIDTH;
	params->height = FRAME_HEIGHT;
	params->physical_width = PHYSICAL_WIDTH;
	params->physical_height = PHYSICAL_HEIGHT;
	params->physical_width_um = 69660;
	params->physical_height_um = 158670;

	params->dsi.mode = BURST_VDO_MODE;
	params->dsi.LANE_NUM = LCM_FOUR_LANE;
	params->dsi.data_format.color_order = LCM_COLOR_ORDER_RGB;
	params->dsi.data_format.trans_seq = LCM_DSI_TRANS_SEQ_MSB_FIRST;
	params->dsi.data_format.padding = LCM_DSI_PADDING_ON_LSB;
	params->dsi.data_format.format = LCM_DSI_FORMAT_RGB888;
	params->dsi.packet_size = 256;
	params->dsi.PS = LCM_PACKED_PS_24BIT_RGB888;

	/* Exact X669C stock timings extracted from boot_a_backup.img @ 0x7cee70 */
	params->dsi.vertical_sync_active = 6;
	params->dsi.vertical_backporch = 28;
	params->dsi.vertical_frontporch = 264;
	params->dsi.vertical_active_line = FRAME_HEIGHT;

	params->dsi.horizontal_sync_active = 16;
	params->dsi.horizontal_backporch = 16;
	params->dsi.horizontal_frontporch = 16;
	params->dsi.horizontal_active_pixel = FRAME_WIDTH;

	params->dsi.HS_TRAIL = 15;
	params->dsi.PLL_CLOCK = 432;
	params->dsi.ssc_disable = 1;
	params->dsi.ssc_range = 4;
	params->dsi.noncont_clock = 1;
	params->dsi.noncont_clock_period = 1;
	params->dsi.esd_check_enable = 0;
	params->dsi.customization_esd_check_enable = 0;

	params->dsi.dynamic_switch_mipi = 1;
	params->dsi.horizontal_backporch_dyn = 38;
	params->dsi.PLL_CLOCK_dyn = 446;

#ifdef CONFIG_MTK_HIGH_FRAME_RATE
	params->dsi.dfps_enable = 1;
	params->dsi.dfps_default_fps = 9000;
	params->dsi.dfps_def_vact_tim_fps = 9000;
	params->dsi.dfps_num = 2;

	/* 90 Hz */
	params->dsi.dfps_params[0].level = DFPS_LEVEL0;
	params->dsi.dfps_params[0].fps = 9000;
	params->dsi.dfps_params[0].vertical_frontporch = 264;
	params->dsi.dfps_params[0].vertical_frontporch_for_low_power = 264;
	params->dsi.dfps_params[0].vact_timing_fps = 9000;
	params->dsi.dfps_params[0].dynamic_switch_mipi = 1;
	params->dsi.dfps_params[0].horizontal_backporch_dyn = 38;
	params->dsi.dfps_params[0].PLL_CLOCK_dyn = 446;

	/* 60 Hz */
	params->dsi.dfps_params[1].level = DFPS_LEVEL1;
	params->dsi.dfps_params[1].fps = 6000;
	params->dsi.dfps_params[1].vertical_frontporch = 1219;
	params->dsi.dfps_params[1].vertical_frontporch_for_low_power = 1219;
	params->dsi.dfps_params[1].vact_timing_fps = 9000;
	params->dsi.dfps_params[1].dynamic_switch_mipi = 1;
	params->dsi.dfps_params[1].horizontal_backporch_dyn = 38;
	params->dsi.dfps_params[1].PLL_CLOCK_dyn = 446;
#endif
}

static void lcm_init(void)
{
	SET_RESET_PIN(1);
	MDELAY(5);
	SET_RESET_PIN(0);
	MDELAY(10);
	SET_RESET_PIN(1);
	MDELAY(25);
	push_table(lcm_init_setting,
		   sizeof(lcm_init_setting) / sizeof(struct LCM_setting_table), 1);
}

static void lcm_suspend(void)
{
	push_table(lcm_suspend_setting,
		   sizeof(lcm_suspend_setting) / sizeof(struct LCM_setting_table), 1);
	SET_RESET_PIN(0);
	MDELAY(10);
}

static void lcm_resume(void)
{
	lcm_init();
}

static unsigned int lcm_compare_id(void)
{
	return 1;
}

struct LCM_DRIVER ft8057_hdp_dsi_vdo_skw_skw_x669c_lcm_drv = {
	.name = "ft8057_hdp_dsi_vdo_skw_skw_x669c",
	.set_util_funcs = lcm_set_util_funcs,
	.get_params = lcm_get_params,
	.init = lcm_init,
	.suspend = lcm_suspend,
	.resume = lcm_resume,
	.compare_id = lcm_compare_id,
};
