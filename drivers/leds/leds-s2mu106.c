// SPDX-License-Identifier: GPL-2.0
/*
 * leds-s2mu106.c - LED class driver for S2MU106 FLASH LEDs.
 *
 * Copyright (C) 2018 Samsung Electronics
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 as
 * published by the Free Software Foundation.
 *
 */

#include <linux/device.h>
#include <linux/err.h>
#include <linux/gpio.h>
#include <linux/init.h>
#include <linux/kernel.h>
#include <linux/leds-s2mu106.h>
#include <linux/mfd/samsung/s2mu106.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/of_gpio.h>
#include <linux/pinctrl/consumer.h>
#include <linux/platform_device.h>
#include <linux/power_supply.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/sysfs.h>

#define CONTROL_I2C	0
#define CONTROL_GPIO	1

/* The camera class is optional when the camera stack is not built. */
extern struct class *camera_class __weak;

static struct s2mu106_fled_data *g_fled_data;

static const char * const s2mu106_fled_mode_string[] = {
	"OFF",
	"TORCH",
	"FLASH",
};

static const char * const s2mu106_fled_operating_mode_string[] = {
	"AUTO",
	"BOOST",
	"TA",
	"SYS",
};

/*Channel values range fron 1 to 3 so 0 value is never obtained check function s2mu106_fled_set_torch_curr*/
static int s2mu106_fled_torch_curr_max[] = {
	-1, 320, 320, 320
};

/*Channel values range fron 1 to 3 so 0 value is never obtained check function s2mu106_fled_set_flash_curr*/
static int s2mu106_fled_flash_curr_max[] = {
	-1, 1600, 1600, 500
};

static void s2mu106_fled_test_read(struct s2mu106_fled_data *fled)
{
	u8 data;
	char str[512] = {0, };
	size_t offset = 0;
	int i, ret;

	if (!fled || !DEBUG_TEST_READ)
		return;

	for (i = 0x0B; i <= 0x67; i++) {
		if (i > 0x0C && i < 0x14)
			continue;
		if (i > 0x15 && i < 0x53)
			continue;
		if (i > 0x63 && i < 0x66)
			continue;
		if (i > 0x67)
			break;

		data = 0;
		if (offset >= sizeof(str) - 1)
			break;
		ret = s2mu106_read_reg(fled->i2c, i, &data);
		if (ret)
			continue;
		offset += scnprintf(str + offset, sizeof(str) - offset,
				    "0x%02x:0x%02x, ", i, data);
	}

	pr_err("%s: %s\n", __func__, str);
}

static int s2mu106_fled_get_flash_curr(struct s2mu106_fled_data *fled, int chan)
{
	int curr = -1;
	int ret;
	u8 data;
	u8 dest;

	if (!fled || chan < 1 || chan > S2MU106_CH_MAX)
		return -EINVAL;

	switch (chan) {
	case 1:
		dest = S2MU106_FLED_CH1_CTRL0;
		break;
	case 2:
		dest = S2MU106_FLED_CH2_CTRL0;
		break;
	default:
		dest = S2MU106_FLED_CH3_CTRL0;
		break;
	}

	ret = s2mu106_read_reg(fled->i2c, dest, &data);
	if (ret)
		return ret;

	data &= S2MU106_CHX_FLASH_IOUT;
	curr = data * 50 + 50;

	pr_info("%s: CH%02d flash curr. = %dmA\n", __func__, chan, curr);

	return curr;
}

static int s2mu106_fled_set_flash_curr(struct s2mu106_fled_data *fled,
				    int chan, int curr)
{
	int ret, curr_set;
	u8 data;
	u8 dest;

	if (!fled || chan < 1 || chan > S2MU106_CH_MAX)
		return -EINVAL;

	switch (chan) {
	case 1:
		dest = S2MU106_FLED_CH1_CTRL0;
		break;
	case 2:
		dest = S2MU106_FLED_CH2_CTRL0;
		break;
	default:
		dest = S2MU106_FLED_CH3_CTRL0;
		break;
	}

	curr = clamp(curr, 50, s2mu106_fled_flash_curr_max[chan]);
	data = (curr - 50) / 50;

	ret = s2mu106_update_reg(fled->i2c, dest, data,
				 S2MU106_CHX_FLASH_IOUT);
	if (ret)
		return ret;

	curr_set = s2mu106_fled_get_flash_curr(fled, chan);
	pr_info("%s: curr: %d, curr_set: %d\n", __func__, curr, curr_set);

	return 0;
}

static int s2mu106_fled_get_torch_curr(struct s2mu106_fled_data *fled,
				    int chan)
{
	int curr = -1;
	int ret;
	u8 data;
	u8 dest;

	if (!fled || chan < 1 || chan > S2MU106_CH_MAX)
		return -EINVAL;

	switch (chan) {
	case 1:
		dest = S2MU106_FLED_CH1_CTRL1;
		break;
	case 2:
		dest = S2MU106_FLED_CH2_CTRL1;
		break;
	default:
		dest = S2MU106_FLED_CH3_CTRL1;
		break;
	}

	ret = s2mu106_read_reg(fled->i2c, dest, &data);
	if (ret)
		return ret;

	data &= S2MU106_CHX_TORCH_IOUT;
	curr = data * 10 + 10;

	pr_info("%s: CH%02d torch curr. = %dmA\n", __func__, chan, curr);

	return curr;
}

static int s2mu106_fled_set_torch_curr(struct s2mu106_fled_data *fled,
				    int chan, int curr)
{
	int ret, curr_set;
	u8 data;
	u8 dest;

	if (!fled || chan < 1 || chan > S2MU106_CH_MAX)
		return -EINVAL;

	switch (chan) {
	case 1:
		dest = S2MU106_FLED_CH1_CTRL1;
		break;
	case 2:
		dest = S2MU106_FLED_CH2_CTRL1;
		break;
	default:
		dest = S2MU106_FLED_CH3_CTRL1;
		break;
	}

	curr = clamp(curr, 10, s2mu106_fled_torch_curr_max[chan]);
	data = (curr - 10) / 10;

	ret = s2mu106_update_reg(fled->i2c, dest, data,
				 S2MU106_CHX_TORCH_IOUT);
	if (ret)
		return ret;

	curr_set = s2mu106_fled_get_torch_curr(fled, chan);
	pr_info("%s: curr: %d, curr_set: %d\n", __func__, curr, curr_set);

	return 0;
}

/**
 * To export Flash current in Torch Mode support
 * Created to separate Movie Mode Current and PreFlash Mode Current
 */
void s2mu106_set_torch_current(enum s2mu106_fled_mode state)
{
	struct s2mu106_fled_data *fled = g_fled_data;

	if (!fled)
		return;

	mutex_lock(&fled->lock);
	pr_info("%s : State(%d)\n", __func__, state);
	if (state == S2MU106_FLED_MODE_TORCH)
		s2mu106_fled_set_torch_curr(fled, 1, fled->preflash_current);
	else if (state == S2MU106_FLED_MODE_MOVIE)
		s2mu106_fled_set_torch_curr(fled, 1, fled->movie_current);
	else
		pr_err("%s : Invalid State\n", __func__);
	mutex_unlock(&fled->lock);
}
EXPORT_SYMBOL_GPL(s2mu106_set_torch_current);

static void s2mu106_fled_operating_mode(struct s2mu106_fled_data *fled, int mode)
{
	u8 value;

	if (!fled)
		return;

	if (fled->set_on_factory) {
		pr_info("%s Factory Status, Return\n", __func__);
		return;
	}

	if (mode < 0 || mode > 3) {
		pr_info("%s, wrong mode\n", __func__);
		mode = AUTO_MODE;
	}

	pr_info("%s = %s\n", __func__,
		s2mu106_fled_operating_mode_string[mode]);

	value = mode << 6;
	s2mu106_update_reg(fled->i2c, S2MU106_FLED_CTRL0, value, 0xC0);
}

static int s2mu106_fled_get_mode(struct s2mu106_fled_data *fled, int chan)
{
	u8 status;
	int ret;

	if (!fled || chan < 1 || chan > S2MU106_CH_MAX)
		return -EINVAL;

	ret = s2mu106_read_reg(fled->i2c, S2MU106_FLED_STATUS1, &status);
	if (ret)
		return ret;

	pr_info("%s: S2MU106_FLED_STATUS1: 0x%02x\n", __func__, status);

	switch (chan) {
	case 1:
		if (status & S2MU106_CH1_FLASH_ON)
			ret = S2MU106_FLED_MODE_FLASH;
		else if (status & S2MU106_CH1_TORCH_ON)
			ret = S2MU106_FLED_MODE_TORCH;
		else
			ret = S2MU106_FLED_MODE_OFF;
		break;
	case 2:
		if (status & S2MU106_CH2_FLASH_ON)
			ret = S2MU106_FLED_MODE_FLASH;
		else if (status & S2MU106_CH2_TORCH_ON)
			ret = S2MU106_FLED_MODE_TORCH;
		else
			ret = S2MU106_FLED_MODE_OFF;
		break;
	case 3:
		if (status & S2MU106_CH3_FLASH_ON)
			ret = S2MU106_FLED_MODE_FLASH;
		else if (status & S2MU106_CH3_TORCH_ON)
			ret = S2MU106_FLED_MODE_TORCH;
		else
			ret = S2MU106_FLED_MODE_OFF;
		break;
	default:
		ret = -EINVAL;
		break;
	}
	return ret;
}

static int s2mu106_fled_set_mode(struct s2mu106_fled_data *fled,
				int chan, int mode)
{
	u8 dest = 0, bit = 0, mask = 0, status = 0;
	int ret;

	if (!fled)
		return -ENODEV;
	if (chan < 1 || chan > S2MU106_CH_MAX ||
	    mode < S2MU106_FLED_MODE_OFF || mode > S2MU106_FLED_MODE_FLASH)
		return -EINVAL;

	pr_info("%s: channel: %d, mode: %d\n", __func__, chan, mode);

	/* 0b000: OFF, 0b101: i2c bit control(on) */
	switch (mode) {
	case S2MU106_FLED_MODE_OFF:
		mask = S2MU106_CHX_FLASH_FLED_EN |
		       S2MU106_CHX_TORCH_FLED_EN;
		bit = 0;
		break;
	case S2MU106_FLED_MODE_FLASH:
		mask = S2MU106_CHX_FLASH_FLED_EN;
		if (fled->control_mode == CONTROL_I2C)
			bit = S2MU106_FLED_EN << 3;
		else
			bit = S2MU106_FLED_GPIO_EN1 << 3;
		break;
	case S2MU106_FLED_MODE_TORCH:
		s2mu106_fled_operating_mode(fled, SYS_MODE);
		mask = S2MU106_CHX_TORCH_FLED_EN;
		if (fled->control_mode == CONTROL_I2C)
			bit = S2MU106_FLED_EN;
		else
			bit = S2MU106_FLED_GPIO_EN2; /* Must match the schematic. */
		break;
	default:
		return -EINVAL;
	}

	switch (chan) {
	case 1:
		dest = S2MU106_FLED_CTRL1;
		break;
	case 2:
		dest = S2MU106_FLED_CTRL2;
		break;
	case 3:
		dest = S2MU106_FLED_CTRL3;
		break;
	default:
		return -EINVAL;
	}

	/* Need to set EN_FLED_PRE bit before mode change. */
	if (mode != S2MU106_FLED_MODE_OFF) {
		ret = s2mu106_update_reg(fled->i2c, S2MU106_FLED_CTRL0,
					 S2MU106_EN_FLED_PRE,
					 S2MU106_EN_FLED_PRE);
		if (ret)
			return ret;
	} else {
		/* If no LED is on, clear EN_FLED_PRE. */
		ret = s2mu106_read_reg(fled->i2c, S2MU106_FLED_STATUS1, &status);
		if (ret)
			return ret;
		if (!(status & S2MU106_FLED_ON_CHECK)) {
			ret = s2mu106_update_reg(fled->i2c, S2MU106_FLED_CTRL0,
						 0, S2MU106_EN_FLED_PRE);
			if (ret)
				return ret;
		}
	}

	ret = s2mu106_update_reg(fled->i2c, dest, bit, mask);
	if (ret)
		return ret;

	if (mode == S2MU106_FLED_MODE_OFF)
		s2mu106_fled_operating_mode(fled, AUTO_MODE);

	return 0;
}

static int s2mu106_fled_set_charger_flash(struct s2mu106_fled_data *fled,
					 bool enable)
{
#if IS_ENABLED(CONFIG_ERD_CHARGER_S2MU106) && IS_ENABLED(CONFIG_POWER_SUPPLY)
	union power_supply_propval value = { .intval = enable };
	int ret;

	if (!fled->psy_chg)
		fled->psy_chg = power_supply_get_by_name("s2mu106-charger");
	if (!fled->psy_chg)
		return -ENODEV;

	ret = power_supply_set_property(fled->psy_chg,
					 POWER_SUPPLY_PROP_ENERGY_AVG, &value);
	if (ret)
		dev_err(fled->dev, "failed to set charger flash state: %d\n", ret);
	return ret;
#else
	return -ENODEV;
#endif
}

static int s2mu106_fled_mode_ctrl(struct s2mu106_fled_data *fled, int state)
{
	int gpio_torch, gpio_flash;
	int ret = 0;

	if (!fled)
		return -ENODEV;

	pr_info("%s : state = %d\n", __func__, state);

	gpio_torch = fled->torch_gpio;
	gpio_flash = fled->flash_gpio;
	if (fled->control_mode == CONTROL_GPIO) {
		ret = gpio_request(gpio_torch, "s2mu106_gpio_torch");
		if (ret)
			return ret;
		ret = gpio_request(gpio_flash, "s2mu106_gpio_flash");
		if (ret) {
			gpio_free(gpio_torch);
			return ret;
		}
	}

	switch (state) {
	case S2MU106_FLED_MODE_OFF:
		if (fled->control_mode == CONTROL_I2C) {
			ret = s2mu106_fled_set_mode(fled, 1, state);
		} else {
			ret = gpio_direction_output(gpio_torch, 0);
			if (!ret)
				ret = gpio_direction_output(gpio_flash, 0);
			s2mu106_fled_operating_mode(fled, SYS_MODE);
		}
		if (fled->is_en_flash) {
			s2mu106_fled_set_charger_flash(fled, false);
			fled->is_en_flash = false;
		}
		break;
	case S2MU106_FLED_MODE_TORCH:
		if (fled->control_mode == CONTROL_I2C) {
			ret = s2mu106_fled_set_mode(fled, 1, state);
		} else {
			s2mu106_fled_operating_mode(fled, SYS_MODE);
			ret = gpio_direction_output(gpio_torch, 1);
		}
		break;
	case S2MU106_FLED_MODE_FLASH:
		ret = s2mu106_fled_set_charger_flash(fled, true);
		fled->is_en_flash = !ret;
		s2mu106_fled_operating_mode(fled, AUTO_MODE);
		if (fled->control_mode == CONTROL_I2C)
			ret = s2mu106_fled_set_mode(fled, 1, state);
		else
			ret = gpio_direction_output(gpio_flash, 1);
		break;
	case S2MU106_FLED_MODE_MOVIE:
	case S2MU106_FLED_MODE_FACTORY:
		ret = s2mu106_fled_set_torch_curr(fled, 1,
				state == S2MU106_FLED_MODE_MOVIE ?
				fled->movie_current : fled->factory_torch_current);
		if (ret)
			break;
		if (fled->control_mode == CONTROL_I2C) {
			ret = s2mu106_fled_set_mode(fled, 1, S2MU106_FLED_MODE_TORCH);
		} else {
			s2mu106_fled_operating_mode(fled, SYS_MODE);
			ret = gpio_direction_output(gpio_torch, 1);
		}
		break;
	default:
		ret = -EINVAL;
		break;
	}

	if (fled->control_mode == CONTROL_GPIO) {
		gpio_free(gpio_torch);
		gpio_free(gpio_flash);
	}

	return ret;
}

int s2mu106_led_mode_ctrl(int state)
{
	struct s2mu106_fled_data *fled = g_fled_data;
	int ret;

	if (!fled)
		return -ENODEV;

	mutex_lock(&fled->lock);
	ret = s2mu106_fled_mode_ctrl(fled, state);
	mutex_unlock(&fled->lock);

	return ret;
}
EXPORT_SYMBOL_GPL(s2mu106_led_mode_ctrl);

static int s2mu106_mode_change_cam_to_leds(enum cam_flash_mode cam_mode)
{
	switch (cam_mode) {
	case CAM_FLASH_MODE_OFF:
		return S2MU106_FLED_MODE_OFF;
	case CAM_FLASH_MODE_SINGLE:
		return S2MU106_FLED_MODE_FLASH;
	case CAM_FLASH_MODE_TORCH:
		return S2MU106_FLED_MODE_TORCH;
	default:
		return -EINVAL;
	}
}

int s2mu106_fled_set_mode_ctrl(int chan, enum cam_flash_mode cam_mode)
{
	struct s2mu106_fled_data *fled = g_fled_data;
	int mode, ret;

	if (!fled)
		return -ENODEV;

	mode = s2mu106_mode_change_cam_to_leds(cam_mode);
	if (chan < 1 || chan > S2MU106_CH_MAX || mode < 0)
		return -EINVAL;

	mutex_lock(&fled->lock);
	ret = s2mu106_fled_set_mode(fled, chan, mode);
	mutex_unlock(&fled->lock);
	if (!ret)
		s2mu106_fled_test_read(fled);

	return ret;
}
EXPORT_SYMBOL_GPL(s2mu106_fled_set_mode_ctrl);

int s2mu106_fled_set_curr(int chan, enum cam_flash_mode cam_mode)
{
	struct s2mu106_fled_data *fled = g_fled_data;
	int mode, curr, ret;

	if (!fled)
		return -ENODEV;

	mode = s2mu106_mode_change_cam_to_leds(cam_mode);
	if (chan < 1 || chan > S2MU106_CH_MAX || mode < 0)
		return -EINVAL;

	mutex_lock(&fled->lock);
	switch (mode) {
	case S2MU106_FLED_MODE_TORCH:
		curr = fled->torch_current;
		ret = s2mu106_fled_set_torch_curr(fled, chan, curr);
		break;
	case S2MU106_FLED_MODE_FLASH:
		curr = fled->flash_current;
		ret = s2mu106_fled_set_flash_curr(fled, chan, curr);
		break;
	default:
		ret = -EINVAL;
		break;
	}
	mutex_unlock(&fled->lock);

	if (!ret)
		s2mu106_fled_test_read(fled);

	return ret;
}
EXPORT_SYMBOL_GPL(s2mu106_fled_set_curr);

int s2mu106_fled_get_curr(int chan, enum cam_flash_mode cam_mode)
{
	struct s2mu106_fled_data *fled = g_fled_data;
	int mode, curr;

	if (!fled)
		return -ENODEV;

	mode = s2mu106_mode_change_cam_to_leds(cam_mode);
	if (chan < 1 || chan > S2MU106_CH_MAX || mode < 0)
		return -EINVAL;

	mutex_lock(&fled->lock);
	switch (mode) {
	case S2MU106_FLED_MODE_TORCH:
		curr = s2mu106_fled_get_torch_curr(fled, chan);
		break;
	case S2MU106_FLED_MODE_FLASH:
		curr = s2mu106_fled_get_flash_curr(fled, chan);
		break;
	default:
		curr = -EINVAL;
		break;
	}
	mutex_unlock(&fled->lock);

	if (curr >= 0)
		s2mu106_fled_test_read(fled);

	return curr;
}
EXPORT_SYMBOL_GPL(s2mu106_fled_get_curr);

static ssize_t fled_flash_curr_show(struct device *dev,
				   struct device_attribute *attr, char *buf)
{
	struct led_classdev *led_cdev = dev_get_drvdata(dev);
	struct s2mu106_fled_data *fled =
		container_of(led_cdev, struct s2mu106_fled_data, cdev);
	ssize_t len = 0;
	int curr, i;

	for (i = 1; i <= S2MU106_CH_MAX; i++) {
		curr = s2mu106_fled_get_flash_curr(fled, i);
		if (curr >= 0)
			len += scnprintf(buf + len, PAGE_SIZE - len,
					 "CH%02d: %dmA, ", i, curr);
	}

	len += scnprintf(buf + len, PAGE_SIZE - len, "\n");
	return len;
}

static ssize_t fled_flash_curr_store(struct device *dev,
				     struct device_attribute *attr,
				     const char *buf, size_t size)
{
	struct led_classdev *led_cdev = dev_get_drvdata(dev);
	struct s2mu106_fled_data *fled =
		container_of(led_cdev, struct s2mu106_fled_data, cdev);
	int chan, curr, ret;

	if (sscanf(buf, "%d %d", &chan, &curr) != 2)
		return -EINVAL;
	if (!fled || chan < 1 || chan > S2MU106_CH_MAX)
		return -EINVAL;

	mutex_lock(&fled->lock);
	ret = s2mu106_fled_set_flash_curr(fled, chan, curr);
	mutex_unlock(&fled->lock);
	if (!ret)
		s2mu106_fled_test_read(fled);

	return ret ? ret : size;
}


static ssize_t fled_torch_curr_show(struct device *dev,
				   struct device_attribute *attr, char *buf)
{
	struct led_classdev *led_cdev = dev_get_drvdata(dev);
	struct s2mu106_fled_data *fled =
		container_of(led_cdev, struct s2mu106_fled_data, cdev);
	ssize_t len = 0;
	int curr, i;

	for (i = 1; i <= S2MU106_CH_MAX; i++) {
		curr = s2mu106_fled_get_torch_curr(fled, i);
		if (curr >= 0)
			len += scnprintf(buf + len, PAGE_SIZE - len,
					 "CH%02d: %dmA, ", i, curr);
	}

	len += scnprintf(buf + len, PAGE_SIZE - len, "\n");
	return len;
}

static ssize_t fled_torch_curr_store(struct device *dev,
				     struct device_attribute *attr,
				     const char *buf, size_t size)
{
	struct led_classdev *led_cdev = dev_get_drvdata(dev);
	struct s2mu106_fled_data *fled =
		container_of(led_cdev, struct s2mu106_fled_data, cdev);
	int chan, curr, ret;

	if (sscanf(buf, "%d %d", &chan, &curr) != 2)
		return -EINVAL;
	if (!fled || chan < 1 || chan > S2MU106_CH_MAX)
		return -EINVAL;

	mutex_lock(&fled->lock);
	ret = s2mu106_fled_set_torch_curr(fled, chan, curr);
	mutex_unlock(&fled->lock);
	if (!ret)
		s2mu106_fled_test_read(fled);

	return ret ? ret : size;
}

static ssize_t fled_mode_show(struct device *dev,
			     struct device_attribute *attr, char *buf)
{
	struct led_classdev *led_cdev = dev_get_drvdata(dev);
	struct s2mu106_fled_data *fled =
		container_of(led_cdev, struct s2mu106_fled_data, cdev);
	ssize_t len = 0;
	int mode, i;

	for (i = 1; i <= S2MU106_CH_MAX; i++) {
		mode = s2mu106_fled_get_mode(fled, i);
		if (mode >= 0 && mode < ARRAY_SIZE(s2mu106_fled_mode_string))
			len += scnprintf(buf + len, PAGE_SIZE - len,
					 "CH%02d: %s, ", i,
					 s2mu106_fled_mode_string[mode]);
	}

	len += scnprintf(buf + len, PAGE_SIZE - len, "\n");
	return len;
}

static ssize_t fled_mode_store(struct device *dev,
			       struct device_attribute *attr,
			       const char *buf, size_t size)
{
	struct led_classdev *led_cdev = dev_get_drvdata(dev);
	struct s2mu106_fled_data *fled =
		container_of(led_cdev, struct s2mu106_fled_data, cdev);
	int chan, mode, ret;

	if (sscanf(buf, "%d %d", &chan, &mode) != 2)
		return -EINVAL;
	if (chan < 1 || chan > S2MU106_CH_MAX ||
	    mode < S2MU106_FLED_MODE_OFF || mode > S2MU106_FLED_MODE_FLASH)
		return -EINVAL;

	mutex_lock(&fled->lock);
	if (fled->control_mode == CONTROL_I2C)
		ret = s2mu106_fled_set_mode(fled, chan, mode);
	else if (mode == S2MU106_FLED_MODE_TORCH)
		ret = s2mu106_fled_mode_ctrl(fled, S2MU106_FLED_MODE_TORCH);
	else if (mode == S2MU106_FLED_MODE_FLASH)
		ret = s2mu106_fled_mode_ctrl(fled, S2MU106_FLED_MODE_FLASH);
	else
		ret = s2mu106_fled_mode_ctrl(fled, S2MU106_FLED_MODE_OFF);
	mutex_unlock(&fled->lock);
	if (!ret)
		s2mu106_fled_test_read(fled);

	return ret ? ret : size;
}

static DEVICE_ATTR_RW(fled_mode);
static DEVICE_ATTR_RW(fled_flash_curr);
static DEVICE_ATTR_RW(fled_torch_curr);

static struct attribute *s2mu106_fled_attrs[] = {
	&dev_attr_fled_mode.attr,
	&dev_attr_fled_flash_curr.attr,
	&dev_attr_fled_torch_curr.attr,
	NULL,
};
ATTRIBUTE_GROUPS(s2mu106_fled);

void s2mu106_fled_set_operation_mode(int mode)
{
	struct s2mu106_fled_data *fled = g_fled_data;

	if (!fled)
		return;

	mutex_lock(&fled->lock);
	if (mode) {
		s2mu106_fled_operating_mode(fled, TA_MODE);
		fled->set_on_factory = 1;
		pr_info("%s: TA only mode set\n", __func__);
	} else {
		fled->set_on_factory = 0;
		s2mu106_fled_operating_mode(fled, AUTO_MODE);
		pr_info("%s: Auto control mode set\n", __func__);
	}
	mutex_unlock(&fled->lock);
}
EXPORT_SYMBOL_GPL(s2mu106_fled_set_operation_mode);

static int s2mu106_fled_init(struct s2mu106_fled_data *fled)
{
	int i, ret;

	pr_info("%s: s2mu106_fled init start\n", __func__);

	fled->is_en_flash = false;
	fled->set_on_factory = 0;
	fled->control_mode = CONTROL_I2C;

	if (gpio_is_valid(fled->flash_gpio) && gpio_is_valid(fled->torch_gpio)) {
		pr_info("%s: s2mu106_fled gpio mode\n", __func__);
		ret = gpio_request(fled->flash_gpio, "s2mu106_gpio_flash");
		if (ret)
			return ret;
		ret = gpio_request(fled->torch_gpio, "s2mu106_gpio_torch");
		if (ret) {
			gpio_free(fled->flash_gpio);
			return ret;
		}
		ret = gpio_direction_output(fled->flash_gpio, 0);
		if (!ret)
			ret = gpio_direction_output(fled->torch_gpio, 0);
		gpio_free(fled->flash_gpio);
		gpio_free(fled->torch_gpio);
		if (ret)
			return ret;

		fled->control_mode = CONTROL_GPIO;
		/* CAM_FLASH_EN -> FLASH gpio mode */
		ret = s2mu106_fled_set_mode(fled, 1, S2MU106_FLED_MODE_FLASH);
		if (ret)
			return ret;
		/* CAM_TORCH_EN -> TORCH gpio mode */
		ret = s2mu106_fled_set_mode(fled, 1, S2MU106_FLED_MODE_TORCH);
		if (ret)
			return ret;
	} else {
		pr_info("%s: s2mu106_fled i2c mode\n", __func__);
	}

	/* for Flash Auto boost */
	ret = s2mu106_update_reg(fled->i2c, S2MU106_FLED_TEST3, 0x20, 0x20);
	if (ret)
		return ret;
	ret = s2mu106_update_reg(fled->i2c, S2MU106_FLED_TEST4, 0x40, 0x40);
	if (ret)
		return ret;

	for (i = 1; i <= S2MU106_CH_MAX; i++) {
		ret = s2mu106_fled_set_flash_curr(fled, i, fled->default_current);
		if (ret)
			return ret;
		ret = s2mu106_fled_set_torch_curr(fled, i, fled->default_current);
		if (ret)
			return ret;
	}
	/* flash current set */
	ret = s2mu106_fled_set_flash_curr(fled, 1, fled->flash_current);
	if (ret)
		return ret;

	/* torch current set */
	ret = s2mu106_fled_set_torch_curr(fled, 1, fled->torch_current);
	if (ret)
		return ret;

	/* w/a: prevent SMPL event in case of flash operation */
	ret = s2mu106_update_reg(fled->i2c, 0x21, 0x4, 0x7);
	if (ret)
		return ret;
	ret = s2mu106_update_reg(fled->i2c, 0x89, 0x0, 0x3);
	if (ret)
		return ret;

#if IS_ENABLED(CONFIG_ERD_CHARGER_S2MU106) && IS_ENABLED(CONFIG_POWER_SUPPLY)
	fled->psy_chg = power_supply_get_by_name("s2mu106-charger");
#endif

	s2mu106_fled_test_read(fled);
	return 0;
}

static void s2mu106_led_pdata_defaults(struct s2mu106_fled_platform_data *pdata)
{
	pdata->flash_gpio = -ENODEV;
	pdata->torch_gpio = -ENODEV;
	pdata->default_current = 50;
	pdata->max_current = 200;
	pdata->flash_current = 600;
	pdata->torch_current = 100;
	pdata->preflash_current = 150;
	pdata->movie_current = 100;
	pdata->factory_torch_current = 200;
	pdata->factory_flash_current = 600;
	pdata->flashlight_current[0] = 45;
	pdata->flashlight_current[1] = 75;
	pdata->flashlight_current[2] = 125;
	pdata->flashlight_current[3] = 195;
	pdata->flashlight_current[4] = 270;
}

#if IS_ENABLED(CONFIG_OF)
static int s2mu106_led_dt_parse_pdata(struct device *dev,
				     struct s2mu106_fled_platform_data *pdata)
{
	const struct {
		const char *name;
		u32 *value;
	} props[] = {
		{ "default_current", &pdata->default_current },
		{ "max_current", &pdata->max_current },
		{ "default_timer", &pdata->default_timer },
		{ "flash_current", &pdata->flash_current },
		{ "torch_current", &pdata->torch_current },
		{ "preflash_current", &pdata->preflash_current },
		{ "movie_current", &pdata->movie_current },
		{ "factory_torch_current", &pdata->factory_torch_current },
		{ "factory_flash_current", &pdata->factory_flash_current },
	};
	struct device_node *led_np, *np, *c_np;
	u32 temp, curr, timer;
	int ret, i;

	led_np = dev->parent->of_node;
	if (!led_np)
		return -ENODEV;

	np = of_get_child_by_name(led_np, "flash_led");
	if (!np || !of_device_is_available(np)) {
		dev_err(dev, "flash_led node is unavailable\n");
		ret = -ENODEV;
		goto dt_out;
	}

	/* Older A21s device trees provide one shared factory current. */
	ret = of_property_read_u32(np, "factory_current", &temp);
	if (!ret) {
		pdata->factory_torch_current = temp;
		pdata->factory_flash_current = temp;
	}

	for (i = 0; i < ARRAY_SIZE(props); i++) {
		ret = of_property_read_u32(np, props[i].name, props[i].value);
		if (ret < 0 && ret != -EINVAL)
			goto dt_err;
	}

	pdata->flash_gpio = of_get_named_gpio(np, "flash-gpio", 0);
	if (pdata->flash_gpio == -EPROBE_DEFER) {
		ret = -EPROBE_DEFER;
		goto dt_err;
	}
	if (pdata->flash_gpio < 0)
		pdata->flash_gpio = -ENODEV;

	pdata->torch_gpio = of_get_named_gpio(np, "torch-gpio", 0);
	if (pdata->torch_gpio == -EPROBE_DEFER) {
		ret = -EPROBE_DEFER;
		goto dt_err;
	}
	if (pdata->torch_gpio < 0)
		pdata->torch_gpio = -ENODEV;

	ret = of_property_read_u32_array(np, "flashlight_current",
					 pdata->flashlight_current,
					 S2MU106_FLASH_LIGHT_MAX);
	if (ret < 0 && ret != -EINVAL)
		goto dt_err;

	pdata->chan_num = of_get_child_count(np);
	if (pdata->chan_num > S2MU106_CH_MAX)
		pdata->chan_num = S2MU106_CH_MAX;
	if (!pdata->chan_num) {
		of_node_put(np);
		return 0;
	}

	pdata->channel = devm_kzalloc(dev,
			sizeof(struct s2mu106_fled_chan) * pdata->chan_num,
			GFP_KERNEL);
	if (!pdata->channel) {
		ret = -ENOMEM;
		goto dt_err;
	}

	for_each_child_of_node(np, c_np) {
		ret = of_property_read_u32(c_np, "id", &temp);
		if (ret < 0)
			goto dt_err;
		if (temp >= S2MU106_CH_MAX)
			continue;

		pdata->channel[temp].id = temp;
		curr = pdata->default_current;
		timer = pdata->default_timer;
		if (of_property_read_u32(c_np, "current", &curr) &&
		    of_property_read_u32_index(np, "current", temp, &curr))
			curr = pdata->default_current;
		if (of_property_read_u32(c_np, "timer", &timer) &&
		    of_property_read_u32_index(np, "timer", temp, &timer))
			timer = pdata->default_timer;
		pdata->channel[temp].curr = curr;
		pdata->channel[temp].timer = timer;
	}

	of_node_put(np);
	return 0;

dt_err:
	dev_err(dev, "DT parsing failed: %d\n", ret);
dt_out:
	of_node_put(np);
	return ret;
}
#endif /* CONFIG_OF */

static ssize_t rear_flash_store(struct device *dev,
				struct device_attribute *attr,
				const char *buf, size_t size)
{
	struct s2mu106_fled_data *fled = dev_get_drvdata(dev);
	int mode = -1;
	int value, ret;
	int flash_current, torch_current;

	if (!fled)
		return -ENODEV;
	ret = kstrtoint(buf, 10, &value);
	if (ret)
		return ret;
	if (value < 0)
		return -EINVAL;

	flash_current = fled->flash_current;
	torch_current = fled->torch_current;

	if (value == 0) {
		mode = S2MU106_FLED_MODE_OFF;
	} else if (value == 1) {
		mode = S2MU106_FLED_MODE_TORCH;
	} else if (value == 2) {
		mode = S2MU106_FLED_MODE_FLASH;
	} else if (value == 100) {
		torch_current = fled->factory_torch_current;
		mode = S2MU106_FLED_MODE_TORCH;
	} else if (value == 200) {
		flash_current = fled->factory_flash_current;
		mode = S2MU106_FLED_MODE_FLASH;
	} else if (value >= 1001 && value <= 1010) {
		mode = S2MU106_FLED_MODE_TORCH;
		if (value <= 1001)
			torch_current = fled->flashlight_current[0];
		else if (value <= 1002)
			torch_current = fled->flashlight_current[1];
		else if (value <= 1004)
			torch_current = fled->flashlight_current[2];
		else if (value <= 1006)
			torch_current = fled->flashlight_current[3];
		else if (value <= 1009)
			torch_current = fled->flashlight_current[4];
	} else {
		return -EINVAL;
	}

	mutex_lock(&fled->lock);
	if (mode == S2MU106_FLED_MODE_OFF) {
		ret = s2mu106_fled_set_flash_curr(fled, 1, fled->flash_current);
		if (!ret)
			ret = s2mu106_fled_set_torch_curr(fled, 1, fled->torch_current);
	} else if (mode == S2MU106_FLED_MODE_TORCH) {
		ret = s2mu106_fled_set_torch_curr(fled, 1, torch_current);
	} else {
		ret = s2mu106_fled_set_flash_curr(fled, 1, flash_current);
	}
	if (!ret && fled->control_mode == CONTROL_I2C)
		ret = s2mu106_fled_set_mode(fled, 1, mode);
	else if (!ret)
		ret = s2mu106_fled_mode_ctrl(fled, mode);
	mutex_unlock(&fled->lock);

	if (!ret) {
		fled->sysfs_input_data = value >= 1001 ? 1 : value;
		s2mu106_fled_test_read(fled);
		return size;
	}

	return ret;
}

static ssize_t rear_flash_show(struct device *dev,
			       struct device_attribute *attr, char *buf)
{
	struct s2mu106_fled_data *fled = dev_get_drvdata(dev);

	if (!fled)
		return -ENODEV;
	return scnprintf(buf, PAGE_SIZE, "%d\n", fled->sysfs_input_data);
}


static DEVICE_ATTR(rear_flash, 0664, rear_flash_show, rear_flash_store);
static DEVICE_ATTR(rear_torch_flash, 0664, rear_flash_show, rear_flash_store);

static void remove_flash_sysfs(struct s2mu106_fled_data *fled)
{
	if (!fled->flash_dev)
		return;

	device_remove_file(fled->flash_dev, &dev_attr_rear_flash);
	device_remove_file(fled->flash_dev, &dev_attr_rear_torch_flash);
	device_destroy(camera_class, 0);
	fled->flash_dev = NULL;
}

static int create_flash_sysfs(struct s2mu106_fled_data *fled)
{
	int ret;

	/* The camera class is shared and may not be built. */
	if (IS_ERR_OR_NULL(camera_class))
		return 0;

	fled->flash_dev = device_create(camera_class, fled->dev, 0, fled, "flash");
	if (IS_ERR(fled->flash_dev)) {
		ret = PTR_ERR(fled->flash_dev);
		fled->flash_dev = NULL;
		dev_err(fled->dev, "failed to create camera flash device: %d\n", ret);
		return ret;
	}

	ret = device_create_file(fled->flash_dev, &dev_attr_rear_flash);
	if (ret)
		goto err;
	ret = device_create_file(fled->flash_dev, &dev_attr_rear_torch_flash);
	if (ret)
		goto err;

	return 0;

err:
	dev_err(fled->dev, "failed to create camera flash sysfs: %d\n", ret);
	remove_flash_sysfs(fled);
	return ret;
}

static int s2mu106_led_probe(struct platform_device *pdev)
{
	struct s2mu106_dev *s2mu106 = dev_get_drvdata(pdev->dev.parent);
	struct s2mu106_fled_platform_data *pdata;
	struct s2mu106_fled_data *fled;
	int ret, i;

	pr_info("%s: s2mu106_fled start\n", __func__);

	if (!s2mu106 || !s2mu106->i2c)
		return -ENODEV;
	if (g_fled_data)
		return -EBUSY;

	fled = devm_kzalloc(&pdev->dev, sizeof(*fled), GFP_KERNEL);
	if (!fled)
		return -ENOMEM;

	fled->dev = &pdev->dev;
	fled->i2c = s2mu106->i2c;
	fled->pdata = devm_kzalloc(&pdev->dev, sizeof(*fled->pdata), GFP_KERNEL);
	if (!fled->pdata)
		return -ENOMEM;

	platform_set_drvdata(pdev, fled);
	mutex_init(&fled->lock);
	pdata = fled->pdata;
	s2mu106_led_pdata_defaults(pdata);

#if IS_ENABLED(CONFIG_OF)
	if (s2mu106->dev->of_node) {
		ret = s2mu106_led_dt_parse_pdata(&pdev->dev, pdata);
		if (ret) {
			dev_err(&pdev->dev, "failed to parse flash LED DT: %d\n", ret);
			goto err_mutex;
		}
	}
#endif

	fled->flash_gpio = pdata->flash_gpio;
	fled->flash_set_gpio = pdata->flash_set_gpio;
	fled->torch_gpio = pdata->torch_gpio;
	fled->default_current = pdata->default_current;
	fled->flash_current = pdata->flash_current;
	fled->torch_current = pdata->torch_current;
	fled->preflash_current = pdata->preflash_current;
	fled->movie_current = pdata->movie_current;
	fled->factory_torch_current = pdata->factory_torch_current;
	fled->factory_flash_current = pdata->factory_flash_current;
	fled->camera_fled_channel = pdata->camera_fled_channel;
	fled->flashlight_channel = pdata->flashlight_channel;
	fled->camera_torch_en_fgpio = pdata->camera_torch_en_fgpio;
	fled->camera_flash_en_fgpio = pdata->camera_flash_en_fgpio;
	fled->flashlight_en_fgpio = pdata->flashlight_en_fgpio;
	for (i = 0; i < S2MU106_FLASH_LIGHT_MAX; i++)
		fled->flashlight_current[i] = pdata->flashlight_current[i];
	if (pdata->channel && pdata->chan_num > 0)
		memcpy(fled->channel, pdata->channel,
		       min_t(int, pdata->chan_num, S2MU106_CH_MAX) *
		       sizeof(fled->channel[0]));

	ret = s2mu106_fled_init(fled);
	if (ret) {
		dev_err(&pdev->dev, "failed to initialize flash LED: %d\n", ret);
		goto err_mutex;
	}

	fled->pinctrl = pinctrl_get(pdev->dev.parent);
	if (IS_ERR(fled->pinctrl)) {
		ret = PTR_ERR(fled->pinctrl);
		fled->pinctrl = NULL;
		if (ret != -ENODEV) {
			dev_err(&pdev->dev, "failed to get pinctrl: %d\n", ret);
			goto err_power;
		}
	}

	fled->cdev.name = "fled-s2mu106";
	fled->cdev.groups = s2mu106_fled_groups;
	ret = led_classdev_register(&pdev->dev, &fled->cdev);
	if (ret) {
		dev_err(&pdev->dev, "failed to register LED class device: %d\n", ret);
		goto err_power;
	}

	ret = create_flash_sysfs(fled);
	if (ret)
		goto err_led;

	/* Expose global state only after all initialization has succeeded. */
	g_fled_data = fled;
	pr_info("%s: s2mu106_fled loaded\n", __func__);
	return 0;

err_led:
	led_classdev_unregister(&fled->cdev);
err_power:
	if (fled->pinctrl)
		pinctrl_put(fled->pinctrl);
	fled->pinctrl = NULL;
#if IS_ENABLED(CONFIG_ERD_CHARGER_S2MU106) && IS_ENABLED(CONFIG_POWER_SUPPLY)
	if (fled->psy_chg)
		power_supply_put(fled->psy_chg);
#endif
	fled->psy_chg = NULL;
err_mutex:
	mutex_destroy(&fled->lock);
	return ret;
}

static int s2mu106_led_select_pinctrl(struct s2mu106_fled_data *fled,
				     const char *state_name)
{
	struct pinctrl_state *state;
	int ret;

	if (!fled->pinctrl)
		return -ENODEV;

	state = pinctrl_lookup_state(fled->pinctrl, state_name);
	if (IS_ERR(state))
		return PTR_ERR(state);

	ret = pinctrl_select_state(fled->pinctrl, state);
	if (ret)
		dev_err(fled->dev, "failed to select pinctrl state %s: %d\n",
			state_name, ret);
	return ret;
}

static int s2mu106_led_suspend(struct device *dev)
{
	struct s2mu106_fled_data *fled = dev_get_drvdata(dev);
	int ret;

	if (!fled)
		return -ENODEV;

	ret = s2mu106_led_select_pinctrl(fled, "flash_suspend");
	if (ret && ret != -ENODEV)
		dev_dbg(fled->dev, "flash suspend pins unavailable: %d\n", ret);

	return 0;
}

static int s2mu106_led_resume(struct device *dev)
{
	struct s2mu106_fled_data *fled = dev_get_drvdata(dev);
	int ret;

	if (!fled)
		return -ENODEV;

	ret = s2mu106_led_select_pinctrl(fled, PINCTRL_STATE_DEFAULT);
	if (ret && ret != -ENODEV)
		dev_dbg(fled->dev, "default flash pins unavailable: %d\n", ret);

	return 0;
}

static const struct dev_pm_ops s2mu106_led_pm_ops = {
	.suspend                = s2mu106_led_suspend,
	.resume                 = s2mu106_led_resume,
};

static int s2mu106_led_remove(struct platform_device *pdev)
{
	struct s2mu106_fled_data *fled = platform_get_drvdata(pdev);

	if (!fled)
		return 0;

	mutex_lock(&fled->lock);
	s2mu106_fled_mode_ctrl(fled, S2MU106_FLED_MODE_OFF);
	mutex_unlock(&fled->lock);

	remove_flash_sysfs(fled);
	led_classdev_unregister(&fled->cdev);
	if (fled->pinctrl)
		pinctrl_put(fled->pinctrl);
	fled->pinctrl = NULL;
#if IS_ENABLED(CONFIG_ERD_CHARGER_S2MU106) && IS_ENABLED(CONFIG_POWER_SUPPLY)
	if (fled->psy_chg)
		power_supply_put(fled->psy_chg);
#endif
	fled->psy_chg = NULL;
	g_fled_data = NULL;
	platform_set_drvdata(pdev, NULL);
	mutex_destroy(&fled->lock);

	return 0;
}

static const struct platform_device_id s2mu106_leds_id[] = {
	{"leds-s2mu106", 0},
	{},
};

static struct platform_driver s2mu106_led_driver = {
	.driver = {
		.name  = "leds-s2mu106",
		.owner = THIS_MODULE,
		.pm = &s2mu106_led_pm_ops,
		},
	.probe  = s2mu106_led_probe,
	.remove = s2mu106_led_remove,
	.id_table = s2mu106_leds_id,
};

static int __init s2mu106_led_driver_init(void)
{
	return platform_driver_register(&s2mu106_led_driver);
}
module_init(s2mu106_led_driver_init);

static void __exit s2mu106_led_driver_exit(void)
{
	platform_driver_unregister(&s2mu106_led_driver);
}
module_exit(s2mu106_led_driver_exit);

MODULE_AUTHOR("Keunho Hwang <keunho.hwang@samsung.com>");
MODULE_DESCRIPTION("SAMSUNG s2mu106 flash LED Driver");
MODULE_LICENSE("GPL");
