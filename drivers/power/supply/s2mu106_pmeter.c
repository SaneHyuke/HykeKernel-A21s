/*
 * s2mu106_pmeter.c - S2MU106 Power Meter Driver
 *
 * Copyright (C) 2016 Samsung Electronics Co.Ltd
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301, USA.
 */
#include <linux/power/s2mu106_pmeter.h>
#include <linux/power/s2m_chg_manager.h>
#include <linux/muic/common/muic.h>
#include <linux/module.h>
#include <linux/slab.h>
#include <linux/delay.h>
#include <linux/limits.h>

#define VOLTAGE_9V	8000
#define VOLTAGE_6P9V	6900
#define VOLTAGE_5V	6000

#define i2c_debug 1

int S2MU106_PM_RWATER = 600;
int S2MU106_PM_VWATER = 100;
int S2MU106_PM_RDRY = 1000;
int S2MU106_PM_VDRY = 100;
int S2MU106_PM_DRY_TIMER_SEC = 10;
int S2MU106_PM_WATER_CHK_DELAY_MSEC = 15;

#if IS_ENABLED(CONFIG_ERD_S2MU106_TYPEC_WATER)
static bool s2mu106_pm_gpadc_water_detector(struct s2mu106_pmeter_data *pmeter, int mode);
static int s2mu106_pm_get_last_gpadc_irq_time(struct s2mu106_pmeter_data *pmeter);
static void s2mu106_pm_dry_handler(struct s2mu106_pmeter_data *pmeter);
static bool s2mu106_pm_gpadc_dry_detector(struct s2mu106_pmeter_data *pmeter);
static int s2mu106_pm_gpadc_check_facwater_extern(struct s2mu106_pmeter_data *pmeter);
static int s2mu106_pm_mask_irq(struct s2mu106_pmeter_data *pmeter,
		bool en, enum pm_type type);
static int s2mu106_pm_gpadc_check_water_extern(struct s2mu106_pmeter_data *pmeter);
static void s2mu106_pm_water_handler(struct s2mu106_pmeter_data *pmeter);
#if !IS_ENABLED(CONFIG_SEC_FACTORY)
static irqreturn_t s2mu106_pm_gpadc_isr(int irq, void *data);
#endif

static const char * const pm_water_status_str[] = {
	"dry_idle",
	"dry_det",
	"water_idle",
	"water_det"
};
#endif

static enum power_supply_property s2mu106_pmeter_props[] = {
	POWER_SUPPLY_PROP_ONLINE,
	POWER_SUPPLY_S2M_PROP_VCHGIN,
	POWER_SUPPLY_S2M_PROP_VWCIN,
	POWER_SUPPLY_S2M_PROP_VBYP,
	POWER_SUPPLY_S2M_PROP_VSYS,
	POWER_SUPPLY_S2M_PROP_VBAT,
	POWER_SUPPLY_S2M_PROP_VGPADC,
	POWER_SUPPLY_S2M_PROP_VCC1,
	POWER_SUPPLY_S2M_PROP_VCC2,
	POWER_SUPPLY_S2M_PROP_ICHGIN,
	POWER_SUPPLY_S2M_PROP_IWCIN,
	POWER_SUPPLY_S2M_PROP_IOTG,
	POWER_SUPPLY_S2M_PROP_ITX,
	POWER_SUPPLY_S2M_PROP_CO_ENABLE,
	POWER_SUPPLY_S2M_PROP_RR_ENABLE,
	/* Donor LSI names remain available alongside the target S2M names. */
	POWER_SUPPLY_LSI_PROP_VCHGIN,
	POWER_SUPPLY_LSI_PROP_VWCIN,
	POWER_SUPPLY_LSI_PROP_VBYP,
	POWER_SUPPLY_LSI_PROP_VSYS,
	POWER_SUPPLY_LSI_PROP_VBAT,
	POWER_SUPPLY_LSI_PROP_VGPADC,
	POWER_SUPPLY_LSI_PROP_VCC1,
	POWER_SUPPLY_LSI_PROP_VCC2,
	POWER_SUPPLY_LSI_PROP_ICHGIN,
	POWER_SUPPLY_LSI_PROP_IWCIN,
	POWER_SUPPLY_LSI_PROP_IOTG,
	POWER_SUPPLY_LSI_PROP_ITX,
	POWER_SUPPLY_LSI_PROP_CO_ENABLE,
	POWER_SUPPLY_LSI_PROP_RR_ENABLE,
	POWER_SUPPLY_LSI_PROP_PM_FACTORY,
#if IS_ENABLED(CONFIG_ERD_S2MU106_TYPEC_WATER)
	POWER_SUPPLY_LSI_PROP_PM_IRQ_TIME,
	POWER_SUPPLY_LSI_PROP_WATER_CHECK,
	POWER_SUPPLY_LSI_PROP_FAC_WATER_CHECK,
	POWER_SUPPLY_LSI_PROP_PD_PSY,
	POWER_SUPPLY_LSI_PROP_WATER_STATUS,
	POWER_SUPPLY_LSI_PROP_SET_TH,
#endif
};

static const unsigned char enable_bit_data[PM_TYPE_MAX] = {
	0x80, 0x40, 0x20, 0x01, 0x08, 0x04, 0x02, 0x80,
	0x40, 0x01, 0x10, 0x80
};

static int s2mu106_pm_write_reg(struct s2mu106_pmeter_data *pmeter, u8 reg, u8 value)
{
	int ret;
#if i2c_debug
	u8 buf = 0;
	int read_ret;

	read_ret = s2mu106_read_reg(pmeter->i2c, reg, &buf);
	if (read_ret)
		buf = 0;
	pr_info("%s addr:%#x, val:%#x->%#x\n", __func__, reg, buf, value);
#endif
	ret = s2mu106_write_reg(pmeter->i2c, reg, value);

	return ret;
}

static int s2mu106_pm_enable(struct s2mu106_pmeter_data *pmeter,
		int mode, enum pm_type type)
{
	u8 addr1 = S2MU106_PM_REQ_BOX_CO1;
	u8 addr2 = S2MU106_PM_REQ_BOX_CO2;
	u8 data1 = 0, data2 = 0;
	int ret;

	if (type < PM_TYPE_VCHGIN || type >= PM_TYPE_MAX)
		return -EINVAL;

	/* Default PM mode = continuous */
	if (mode == REQUEST_RESPONSE_MODE) {
		pr_info("%s PM mode : Request Response mode (RR)\n", __func__);
		addr1 = S2MU106_PM_REQ_BOX_RR1;
		addr2 = S2MU106_PM_REQ_BOX_RR2;
	} else if (mode != CONTINUOUS_MODE) {
		return -EINVAL;
	}

	ret = s2mu106_read_reg(pmeter->i2c, addr1, &data1);
	if (ret)
		return ret;
	ret = s2mu106_read_reg(pmeter->i2c, addr2, &data2);
	if (ret)
		return ret;

	switch (type) {
	case PM_TYPE_VCHGIN ... PM_TYPE_VGPADC:
	case PM_TYPE_VCC2:
		data1 |= enable_bit_data[type];
		break;
	case PM_TYPE_ICHGIN:
	case PM_TYPE_IWCIN:
	case PM_TYPE_IOTG:
	case PM_TYPE_ITX:
		data2 |= enable_bit_data[type];
		break;
	default:
		return -EINVAL;
	}

	ret = s2mu106_pm_write_reg(pmeter, addr1, data1);
	if (ret)
		return ret;
	ret = s2mu106_pm_write_reg(pmeter, addr2, data2);

	pr_info("%s data1 : 0x%2x, data2 0x%2x\n", __func__, data1, data2);
	return ret;
}

static int s2mu106_pm_set_gpadc_mode(struct s2mu106_pmeter_data *pmeter,
		enum pm_mode mode)
{
	u8 r_val = 0, w_val;
	int ret;

	ret = s2mu106_read_reg(pmeter->i2c, S2MU106_PM_CTRL4, &r_val);
	if (ret)
		return ret;
	w_val = (r_val & ~S2MU106_PM_CTRL4_PM_IOUT_SEL);

	if (mode == PM_RMODE) {
		w_val |= S2MU106_PM_CTRL4_PM_IOUT_SEL_RMODE;
	} else if (mode == PM_VMODE) {
		w_val |= S2MU106_PM_CTRL4_PM_IOUT_SEL_VMODE;
	} else if (mode == PM_MODE_NONE) {
		w_val &= ~S2MU106_PM_CTRL4_PM_IOUT_SEL;
	} else {
		pr_err("%s invalid mode param(%d)\n", __func__, mode);
		return -EINVAL;
	}

	if (w_val != r_val) {
		pr_info("%s mode:%d, reg_val(%#x->%#x)\n", __func__, mode, r_val, w_val);
		return s2mu106_pm_write_reg(pmeter, S2MU106_PM_CTRL4, w_val);
	}

	return 0;
}

#if IS_ENABLED(CONFIG_ERD_S2MU106_TYPEC_WATER)
static int s2mu106_pm_set_gpadc_hyst_lev(struct s2mu106_pmeter_data *pmeter,
		int new_hyst_lev)
{
	u8 r_val = 0, w_val;
	int ret;

	ret = s2mu106_read_reg(pmeter->i2c, S2MU106_PM_HYST_LEVEL4, &r_val);
	if (ret)
		return ret;
	w_val = (r_val & ~HYST_LEV_VGPADC_MASK);
	w_val |= (new_hyst_lev << HYST_LEV_VGPADC_SHIFT);

	if (w_val != r_val) {
		pr_info("%s new_hyst_lev:%d, reg_val(%#x->%#x)\n", __func__,
			new_hyst_lev, r_val, w_val);
		return s2mu106_pm_write_reg(pmeter, S2MU106_PM_HYST_LEVEL4, w_val);
	}

	return 0;
}
#endif

static void s2mu106_pm_factory(struct s2mu106_pmeter_data *pmeter)
{
	pr_info("%s, FACTORY Enter, Powermeter off\n", __func__);
	s2mu106_pm_write_reg(pmeter, S2MU106_PM_CO_MASK1, 0xFF);
	s2mu106_pm_write_reg(pmeter, S2MU106_PM_CO_MASK2, 0xFF);
}

static int s2mu106_pm_get_code(struct s2mu106_pmeter_data *pmeter,
		u8 reg1, u8 reg2)
{
	u8 data1 = 0, data2 = 0;
	int ret;

	ret = s2mu106_read_reg(pmeter->i2c, reg1, &data1);
	if (ret)
		return ret;
	ret = s2mu106_read_reg(pmeter->i2c, reg2, &data2);
	if (ret)
		return ret;

	return (data1 << 4) | (data2 >> 4);
}

static int s2mu106_pm_get_scaled(struct s2mu106_pmeter_data *pmeter,
		u8 reg1, u8 reg2, int multiplier, int divisor)
{
	int code;

	code = s2mu106_pm_get_code(pmeter, reg1, reg2);
	if (code < 0)
		return code;

	return code * multiplier / divisor;
}

static int s2mu106_pm_get_vchgin(struct s2mu106_pmeter_data *pmeter)
{
	return s2mu106_pm_get_scaled(pmeter, S2MU106_PM_VAL1_VCHGIN,
			S2MU106_PM_VAL2_VCHGIN, 5, 1);
}

static int s2mu106_pm_get_vwcin(struct s2mu106_pmeter_data *pmeter)
{
	return s2mu106_pm_get_scaled(pmeter, S2MU106_PM_VAL1_VWCIN,
			S2MU106_PM_VAL2_VWCIN, 5, 1);
}

static int s2mu106_pm_get_vbyp(struct s2mu106_pmeter_data *pmeter)
{
	return s2mu106_pm_get_scaled(pmeter, S2MU106_PM_VAL1_VBYP,
			S2MU106_PM_VAL2_VBYP, 5, 1);
}

static int s2mu106_pm_get_vsysa(struct s2mu106_pmeter_data *pmeter)
{
	return s2mu106_pm_get_scaled(pmeter, S2MU106_PM_VAL1_VSYS,
			S2MU106_PM_VAL2_VSYS, 25, 10);
}

static int s2mu106_pm_get_vbata(struct s2mu106_pmeter_data *pmeter)
{
	return s2mu106_pm_get_scaled(pmeter, S2MU106_PM_VAL1_VBAT,
			S2MU106_PM_VAL2_VBAT, 25, 10);
}

static int _s2mu106_pm_get_gpadc_code(struct s2mu106_pmeter_data *pmeter)
{
	int code;

	code = s2mu106_pm_get_code(pmeter, S2MU106_PM_VAL1_VGPADC,
			S2MU106_PM_VAL2_VGPADC);
#if i2c_debug
	pr_info("%s code:%d\n", __func__, code);
#endif
	return code;
}

static int s2mu106_pm_get_vgpadc(struct s2mu106_pmeter_data *pmeter)
{
	int code;

	code = _s2mu106_pm_get_gpadc_code(pmeter);
	if (code < 0)
		return code;

	return code * 10 / 4;
}

#if IS_ENABLED(CONFIG_ERD_S2MU106_TYPEC_WATER)
static void s2mu106_pm_append_sample(char *str, size_t *len, int value)
{
	size_t remaining;
	size_t written;
	int ret;

	if (*len >= MAX_BUF_SIZE)
		return;
	remaining = MAX_BUF_SIZE - *len;
	ret = scnprintf(str + *len, remaining, "%d, ", value);
	if (ret < 0)
		return;
	written = (size_t)ret;
	if (written > remaining)
		written = remaining;
	*len += written;
}

static int s2mu106_pm_get_vgpadc_extern(struct s2mu106_pmeter_data *pmeter)
{
	int vgpadc = 0;
	int buf[20] = {0, };
	int i;
	char str[MAX_BUF_SIZE] = {0, };
	size_t len = 0;

	mutex_lock(&pmeter->water_mutex);
	s2mu106_pm_mask_irq(pmeter, true, PM_TYPE_VGPADC);
	s2mu106_pm_set_gpadc_hyst_lev(pmeter, HYST_LEV_VGPADC_MAX);
	s2mu106_pm_set_gpadc_mode(pmeter, PM_VMODE);

	for (i = 0; i < 20; i++) {
		usleep_range(5000, 5100);
		buf[i] = s2mu106_pm_get_vgpadc(pmeter);
		s2mu106_pm_append_sample(str, &len, buf[i]);
	}
	vgpadc = buf[5];
	pr_info("%s %s(mV)\n", __func__, str);

	s2mu106_pm_set_gpadc_mode(pmeter, PM_RMODE);
	s2mu106_pm_set_gpadc_hyst_lev(pmeter, HYST_LEV_VGPADC_DEFALUT);
	s2mu106_pm_mask_irq(pmeter, false, PM_TYPE_VGPADC);
	mutex_unlock(&pmeter->water_mutex);

	return vgpadc;
}
#else
static int s2mu106_pm_get_vgpadc_extern(struct s2mu106_pmeter_data *pmeter)
{
	int vgpadc = 0;

	s2mu106_pm_set_gpadc_mode(pmeter, PM_VMODE);
	msleep(30);
	vgpadc = s2mu106_pm_get_vgpadc(pmeter);

	return vgpadc;
}
#endif

static int s2mu106_pm_get_vcc1(struct s2mu106_pmeter_data *pmeter)
{
	return s2mu106_pm_get_scaled(pmeter, S2MU106_PM_VAL1_VCC1,
			S2MU106_PM_VAL2_VCC1, 625, 1000);
}

static int s2mu106_pm_get_vcc2(struct s2mu106_pmeter_data *pmeter)
{
	return s2mu106_pm_get_scaled(pmeter, S2MU106_PM_VAL1_VCC2,
			S2MU106_PM_VAL2_VCC2, 625, 1000);
}

static int s2mu106_pm_get_ichgin(struct s2mu106_pmeter_data *pmeter)
{
	return s2mu106_pm_get_code(pmeter, S2MU106_PM_VAL1_ICHGIN,
			S2MU106_PM_VAL2_ICHGIN);
}

static int s2mu106_pm_get_iwcin(struct s2mu106_pmeter_data *pmeter)
{
	return s2mu106_pm_get_code(pmeter, S2MU106_PM_VAL1_IWCIN,
			S2MU106_PM_VAL2_IWCIN);
}

static int s2mu106_pm_get_iotg(struct s2mu106_pmeter_data *pmeter)
{
	return s2mu106_pm_get_code(pmeter, S2MU106_PM_VAL1_IOTG,
			S2MU106_PM_VAL2_IOTG);
}

static int s2mu106_pm_get_itx(struct s2mu106_pmeter_data *pmeter)
{
	return s2mu106_pm_get_code(pmeter, S2MU106_PM_VAL1_ITX,
			S2MU106_PM_VAL2_ITX);
}

static int s2mu106_pm_get_measurement(struct s2mu106_pmeter_data *pmeter,
		enum s2m_power_supply_property prop)
{
	switch (prop) {
	case POWER_SUPPLY_S2M_PROP_VCHGIN:
		return s2mu106_pm_get_vchgin(pmeter);
	case POWER_SUPPLY_S2M_PROP_VWCIN:
		return s2mu106_pm_get_vwcin(pmeter);
	case POWER_SUPPLY_S2M_PROP_VBYP:
		return s2mu106_pm_get_vbyp(pmeter);
	case POWER_SUPPLY_S2M_PROP_VSYS:
		return s2mu106_pm_get_vsysa(pmeter);
	case POWER_SUPPLY_S2M_PROP_VBAT:
		return s2mu106_pm_get_vbata(pmeter);
	case POWER_SUPPLY_S2M_PROP_VGPADC:
		return s2mu106_pm_get_vgpadc_extern(pmeter);
	case POWER_SUPPLY_S2M_PROP_VCC1:
		return s2mu106_pm_get_vcc1(pmeter);
	case POWER_SUPPLY_S2M_PROP_VCC2:
		return s2mu106_pm_get_vcc2(pmeter);
	case POWER_SUPPLY_S2M_PROP_ICHGIN:
		return s2mu106_pm_get_ichgin(pmeter);
	case POWER_SUPPLY_S2M_PROP_IWCIN:
		return s2mu106_pm_get_iwcin(pmeter);
	case POWER_SUPPLY_S2M_PROP_IOTG:
		return s2mu106_pm_get_iotg(pmeter);
	case POWER_SUPPLY_S2M_PROP_ITX:
		return s2mu106_pm_get_itx(pmeter);
	default:
		return -EINVAL;
	}
}

static enum s2m_power_supply_property s2mu106_pm_lsi_measurement(int prop)
{
	switch (prop) {
	case POWER_SUPPLY_LSI_PROP_VCHGIN:
		return POWER_SUPPLY_S2M_PROP_VCHGIN;
	case POWER_SUPPLY_LSI_PROP_VWCIN:
		return POWER_SUPPLY_S2M_PROP_VWCIN;
	case POWER_SUPPLY_LSI_PROP_VBYP:
		return POWER_SUPPLY_S2M_PROP_VBYP;
	case POWER_SUPPLY_LSI_PROP_VSYS:
		return POWER_SUPPLY_S2M_PROP_VSYS;
	case POWER_SUPPLY_LSI_PROP_VBAT:
		return POWER_SUPPLY_S2M_PROP_VBAT;
	case POWER_SUPPLY_LSI_PROP_VGPADC:
		return POWER_SUPPLY_S2M_PROP_VGPADC;
	case POWER_SUPPLY_LSI_PROP_VCC1:
		return POWER_SUPPLY_S2M_PROP_VCC1;
	case POWER_SUPPLY_LSI_PROP_VCC2:
		return POWER_SUPPLY_S2M_PROP_VCC2;
	case POWER_SUPPLY_LSI_PROP_ICHGIN:
		return POWER_SUPPLY_S2M_PROP_ICHGIN;
	case POWER_SUPPLY_LSI_PROP_IWCIN:
		return POWER_SUPPLY_S2M_PROP_IWCIN;
	case POWER_SUPPLY_LSI_PROP_IOTG:
		return POWER_SUPPLY_S2M_PROP_IOTG;
	case POWER_SUPPLY_LSI_PROP_ITX:
		return POWER_SUPPLY_S2M_PROP_ITX;
	default:
		return POWER_SUPPLY_S2M_PROP_MAX;
	}
}

static int s2mu106_pm_get_property(struct power_supply *psy,
		enum power_supply_property psp,
		union power_supply_propval *val)
{
	struct s2mu106_pmeter_data *pmeter = power_supply_get_drvdata(psy);
	enum s2m_power_supply_property s2m_psp;

	if (pmeter->removing)
		return -ENODEV;

	switch ((int)psp) {
	case POWER_SUPPLY_PROP_ONLINE:
		val->intval = 1;
		return 0;
	case POWER_SUPPLY_S2M_PROP_MIN ... POWER_SUPPLY_S2M_PROP_MAX:
		val->intval = s2mu106_pm_get_measurement(pmeter,
			(enum s2m_power_supply_property)psp);
		return val->intval < 0 ? val->intval : 0;
	case POWER_SUPPLY_LSI_PROP_MIN ... POWER_SUPPLY_LSI_PROP_MAX:
		s2m_psp = s2mu106_pm_lsi_measurement(psp);
		if (s2m_psp != POWER_SUPPLY_S2M_PROP_MAX) {
			val->intval = s2mu106_pm_get_measurement(pmeter, s2m_psp);
			return val->intval < 0 ? val->intval : 0;
		}
#if IS_ENABLED(CONFIG_ERD_S2MU106_TYPEC_WATER)
		switch ((int)psp) {
		case POWER_SUPPLY_LSI_PROP_PM_IRQ_TIME:
			val->intval = s2mu106_pm_get_last_gpadc_irq_time(pmeter);
			return 0;
		case POWER_SUPPLY_LSI_PROP_WATER_CHECK:
			val->intval = s2mu106_pm_gpadc_check_water_extern(pmeter);
			return 0;
		case POWER_SUPPLY_LSI_PROP_FAC_WATER_CHECK:
			val->intval = s2mu106_pm_gpadc_check_facwater_extern(pmeter);
			return 0;
		}
#endif
		return -EINVAL;
	default:
		return -EINVAL;
	}
}

#if IS_ENABLED(CONFIG_ERD_S2MU106_TYPEC_WATER)
static int s2mu106_pm_set_threshold(struct s2mu106_pmeter_data *pmeter,
		unsigned int packed)
{
	enum s2m_water_treshold type = packed >> 16;
	int value = packed & 0xffff;

	if (type < TH_PM_RWATER || type > TH_PM_WATER_DELAY)
		return -EINVAL;
	if (type == TH_PM_DRY_TIMER && value < 1)
		return -EINVAL;

	switch (type) {
	case TH_PM_RWATER:
		S2MU106_PM_RWATER = value;
		break;
	case TH_PM_VWATER:
		S2MU106_PM_VWATER = value;
		break;
	case TH_PM_RDRY:
		S2MU106_PM_RDRY = value;
		break;
	case TH_PM_VDRY:
		S2MU106_PM_VDRY = value;
		break;
	case TH_PM_DRY_TIMER:
		S2MU106_PM_DRY_TIMER_SEC = value;
		break;
	case TH_PM_WATER_DELAY:
		S2MU106_PM_WATER_CHK_DELAY_MSEC = value;
		break;
	default:
		return -EINVAL;
	}
	pr_info("%s type:%d, value:%d\n", __func__, type, value);

	return 0;
}
#endif

static int s2mu106_pm_set_property(struct power_supply *psy,
		enum power_supply_property psp,
		const union power_supply_propval *val)
{
	struct s2mu106_pmeter_data *pmeter = power_supply_get_drvdata(psy);

	if (pmeter->removing)
		return -ENODEV;

	switch ((int)psp) {
	case POWER_SUPPLY_PROP_ONLINE:
		return 0;
	case POWER_SUPPLY_S2M_PROP_CO_ENABLE:
		return s2mu106_pm_enable(pmeter, CONTINUOUS_MODE, val->intval);
	case POWER_SUPPLY_S2M_PROP_RR_ENABLE:
		return s2mu106_pm_enable(pmeter, REQUEST_RESPONSE_MODE, val->intval);
	case POWER_SUPPLY_LSI_PROP_CO_ENABLE:
		return s2mu106_pm_enable(pmeter, CONTINUOUS_MODE, val->intval);
	case POWER_SUPPLY_LSI_PROP_RR_ENABLE:
		return s2mu106_pm_enable(pmeter, REQUEST_RESPONSE_MODE, val->intval);
	case POWER_SUPPLY_LSI_PROP_PM_FACTORY:
		s2mu106_pm_factory(pmeter);
		return 0;
#if IS_ENABLED(CONFIG_ERD_S2MU106_TYPEC_WATER)
	case POWER_SUPPLY_LSI_PROP_PD_PSY:
		mutex_lock(&pmeter->pmeter_mutex);
		if (pmeter->removing) {
			mutex_unlock(&pmeter->pmeter_mutex);
			return -ENODEV;
		}
		schedule_delayed_work(&pmeter->late_init_work, 0);
		mutex_unlock(&pmeter->pmeter_mutex);
		return 0;
	case POWER_SUPPLY_LSI_PROP_WATER_STATUS:
		mutex_lock(&pmeter->pmeter_mutex);
		if (pmeter->removing) {
			mutex_unlock(&pmeter->pmeter_mutex);
			return -ENODEV;
		}
		schedule_delayed_work(&pmeter->pwr_off_chk_work, 0);
		mutex_unlock(&pmeter->pmeter_mutex);
		return 0;
	case POWER_SUPPLY_LSI_PROP_SET_TH:
		return s2mu106_pm_set_threshold(pmeter, val->intval);
#endif
	default:
		return -EINVAL;
	}
}

static int s2mu106_pm_property_is_writeable(struct power_supply *psy,
		enum power_supply_property psp)
{
	switch ((int)psp) {
	case POWER_SUPPLY_PROP_ONLINE:
	case POWER_SUPPLY_S2M_PROP_CO_ENABLE:
	case POWER_SUPPLY_S2M_PROP_RR_ENABLE:
	case POWER_SUPPLY_LSI_PROP_CO_ENABLE:
	case POWER_SUPPLY_LSI_PROP_RR_ENABLE:
	case POWER_SUPPLY_LSI_PROP_PM_FACTORY:
		return 1;
#if IS_ENABLED(CONFIG_ERD_S2MU106_TYPEC_WATER)
	case POWER_SUPPLY_LSI_PROP_PD_PSY:
	case POWER_SUPPLY_LSI_PROP_WATER_STATUS:
	case POWER_SUPPLY_LSI_PROP_SET_TH:
		return 1;
#endif
	default:
		return 0;
	}
}

#if IS_ENABLED(CONFIG_ERD_S2MU106_TYPEC_WATER)
static int s2mu106_pm_psy_set_property(struct power_supply *psy,
		int prop, union power_supply_propval *value)
{
	if (!psy)
		return -ENODEV;

	return power_supply_set_property(psy, (enum power_supply_property)prop, value);
}

static int s2mu106_pm_psy_get_property(struct power_supply *psy,
		int prop, union power_supply_propval *value)
{
	if (!psy)
		return -ENODEV;

	return power_supply_get_property(psy, (enum power_supply_property)prop, value);
}

static int s2mu106_pm_set_gpadc_co_en(struct s2mu106_pmeter_data *pmeter,
		bool en)
{
	u8 r_val = 0, w_val;
	int ret;

	ret = s2mu106_read_reg(pmeter->i2c, S2MU106_PM_REQ_BOX_CO1, &r_val);
	if (ret)
		return ret;
	if (en)
		w_val = (r_val | S2MU106_PM_REQ_BOX_CO1_VGPADCC);
	else
		w_val = (r_val & ~S2MU106_PM_REQ_BOX_CO1_VGPADCC);

	if (w_val != r_val) {
		pr_info("%s en:%d, reg_val(%#x->%#x)\n", __func__, en, r_val, w_val);
		return s2mu106_pm_write_reg(pmeter, S2MU106_PM_REQ_BOX_CO1, w_val);
	}

	return 0;
}

static void s2mu106_pm_set_gpadc_en(struct s2mu106_pmeter_data *pmeter,
		bool en)
{
	if (en) {
		s2mu106_pm_set_gpadc_mode(pmeter, PM_RMODE);
		s2mu106_pm_set_gpadc_co_en(pmeter, true);
	} else {
		s2mu106_pm_set_gpadc_co_en(pmeter, false);
		s2mu106_pm_set_gpadc_mode(pmeter, PM_MODE_NONE);
	}
}

static int s2mu106_pm_get_rgpadc(struct s2mu106_pmeter_data *pmeter)
{
	int rvpadc = 0;
	int code = _s2mu106_pm_get_gpadc_code(pmeter);

	if (code < 0)
		return code;

	/* considering parallel pull-down 3M resistance */
	if (code >= 2400 && code <= 2800) {
		pr_err("%s invalid code(%d)\n", __func__, code);
		code = 2399;
	}
	rvpadc = (3000 * code) / (2400 - code);

	return rvpadc; /* [kohm] */
}

static int s2mu106_pm_mask_irq(struct s2mu106_pmeter_data *pmeter,
		bool en, enum pm_type type)
{
	u8 addr, r_val = 0, w_val;
	int ret;

	if (type < PM_TYPE_VCHGIN || type >= PM_TYPE_MAX)
		return -EINVAL;
	if (type < PM_TYPE_ICHGIN)
		addr = S2MU106_PM_INT1_MASK;
	else
		addr = S2MU106_PM_INT2_MASK;

	ret = s2mu106_read_reg(pmeter->i2c, addr, &r_val);
	if (ret)
		return ret;
	if (en) /* Mask IRQ */
		w_val = (r_val | enable_bit_data[type]);
	else
		w_val = (r_val & ~enable_bit_data[type]);

	if (r_val != w_val) {
		ret = s2mu106_pm_write_reg(pmeter, addr, w_val);
		pr_info("%s addr(%#x), val(%#x->%#x)\n", __func__, addr, r_val, w_val);
		return ret;
	}

	return 0;
}

static int s2mu106_pm_gpadc_check_water_extern(struct s2mu106_pmeter_data *pmeter)
{
	int ret = false;
	int vgpadc[20] = {0, };
	int i;
	char str[MAX_BUF_SIZE] = {0, };
	size_t len = 0;

	mutex_lock(&pmeter->water_mutex);
	pr_info("%s water_status(%s)\n", __func__, pm_water_status_str[pmeter->water_status]);

	if (pmeter->water_status == PM_WATER_IDLE) {
		ret = true;
		goto exit;
	}

	s2mu106_pm_set_gpadc_mode(pmeter, PM_RMODE);
	usleep_range(5000, 5100);
	ret = s2mu106_pm_gpadc_water_detector(pmeter, PM_WATER_SALT);
	if (ret) {
		s2mu106_pm_mask_irq(pmeter, true, PM_TYPE_VGPADC);
		s2mu106_pm_set_gpadc_hyst_lev(pmeter, HYST_LEV_VGPADC_MAX);
		s2mu106_pm_set_gpadc_mode(pmeter, PM_VMODE);

		for (i = 0; i < 20; i++) {
			usleep_range(5000, 5100);
			vgpadc[i] = s2mu106_pm_get_vgpadc(pmeter);
			s2mu106_pm_append_sample(str, &len, vgpadc[i]);
		}
		pr_info("%s %s(mV)\n", __func__, str);

		if (vgpadc[4] >= S2MU106_PM_VWATER) {
			ret = true;
			s2mu106_pm_water_handler(pmeter);
		} else {
			ret = false;
		}

		s2mu106_pm_set_gpadc_mode(pmeter, PM_RMODE);
		s2mu106_pm_set_gpadc_hyst_lev(pmeter, HYST_LEV_VGPADC_DEFALUT);
		s2mu106_pm_mask_irq(pmeter, false, PM_TYPE_VGPADC);
	}
exit:
	mutex_unlock(&pmeter->water_mutex);

	return ret;
}

static int s2mu106_pm_gpadc_check_facwater_extern(struct s2mu106_pmeter_data *pmeter)
{
	int rgpadc = 0;
	int res = false;

	mutex_lock(&pmeter->water_mutex);
	s2mu106_pm_set_gpadc_mode(pmeter, PM_RMODE);
	msleep(50);

	rgpadc = s2mu106_pm_get_rgpadc(pmeter);
	if (rgpadc >= 0 && rgpadc <= 300)
		res = true;

	pr_info("%s res:%d, gpadc:%d(kohm)\n", __func__, res, rgpadc);
	s2mu106_pm_set_gpadc_mode(pmeter, PM_MODE_NONE);
	mutex_unlock(&pmeter->water_mutex);

	return res;
}

static void s2mu106_pm_set_water_status(struct s2mu106_pmeter_data *pmeter,
		enum pm_water_status new_status)
{
	if (pmeter->water_status != new_status) {
		pr_info("%s water_status(%s->%s)\n", __func__,
			pm_water_status_str[pmeter->water_status],
			pm_water_status_str[new_status]);
		pmeter->water_status = new_status;
	}
}

static int s2mu106_pm_get_last_gpadc_irq_time(struct s2mu106_pmeter_data *pmeter)
{
	struct timespec64 now, delta;
	s64 elapsed_ns;

	if (!pmeter->last_gpadc_irq.tv_sec && !pmeter->last_gpadc_irq.tv_nsec)
		return 0;

	ktime_get_real_ts64(&now);
	delta = timespec64_sub(now, pmeter->last_gpadc_irq);
	elapsed_ns = timespec64_to_ns(&delta);
	if (elapsed_ns <= 0)
		return 0;
	if (elapsed_ns >= (s64)INT_MAX * NSEC_PER_MSEC)
		return INT_MAX;

	return (int)(elapsed_ns / NSEC_PER_MSEC); /* [ms] */
}

static void s2mu106_pm_water_handler(struct s2mu106_pmeter_data *pmeter)
{
	union power_supply_propval value;

	mutex_lock(&pmeter->pmeter_mutex);
	if (pmeter->removing || !pmeter->muic_psy) {
		pr_err("%s driver is removing or muic power supply is unavailable\n",
			__func__);
		mutex_unlock(&pmeter->pmeter_mutex);
		return;
	}

	__pm_stay_awake(pmeter->water_work_ws);
	pr_info("%s\n", __func__);
	s2mu106_pm_set_water_status(pmeter, PM_WATER_IDLE);

	/* Notify to muic to set hiccup and prevent next cable work. */
	value.intval = true;
	s2mu106_pm_psy_set_property(pmeter->muic_psy,
		(enum power_supply_property)POWER_SUPPLY_LSI_PROP_WATER_STATUS, &value);

	s2mu106_pm_mask_irq(pmeter, true, PM_TYPE_VGPADC);
	s2mu106_pm_set_gpadc_hyst_lev(pmeter, HYST_LEV_VGPADC_MAX);
	s2mu106_pm_set_gpadc_mode(pmeter, PM_MODE_NONE);
	pmeter->water_work_call_cnt = 0;
	cancel_delayed_work(&pmeter->water_work);
	schedule_delayed_work(&pmeter->water_work,
		msecs_to_jiffies(S2MU106_PM_DRY_TIMER_SEC * 1000));
	__pm_relax(pmeter->water_work_ws);
	mutex_unlock(&pmeter->pmeter_mutex);
}

static void s2mu106_pm_water_work(struct work_struct *work)
{
	struct s2mu106_pmeter_data *pmeter =
		container_of(work, struct s2mu106_pmeter_data, water_work.work);
	union power_supply_propval value = { .intval = -ENODEV };
	int is_dry = 0, vchgin = 0;

	if (pmeter->removing)
		return;
	__pm_stay_awake(pmeter->water_work_ws);
	vchgin = s2mu106_pm_get_vchgin(pmeter);

	if (pmeter->water_status != PM_WATER_IDLE) {
		pr_err("%s invalid water_status:%s\n", __func__,
			pm_water_status_str[pmeter->water_status]);
		goto exit;
	} else if (vchgin < 0 || IS_VCHGIN_IN(vchgin)) {
		pr_err("%s invalid code or vchgin(%d)\n", __func__, vchgin);
		goto exit;
	} else if (!pmeter->pdic_psy || !pmeter->muic_psy) {
		pr_err("%s pdic or muic power supply is not available\n", __func__);
		goto exit;
	}

	pmeter->water_work_call_cnt++;
	pr_info("%s called_cnt:%d, workqueue_itv:%d(sec)\n", __func__,
		pmeter->water_work_call_cnt, S2MU106_PM_DRY_TIMER_SEC);
	s2mu106_pm_set_water_status(pmeter, PM_DRY_DETECTING);
	s2mu106_pm_set_gpadc_mode(pmeter, PM_RMODE);

	mutex_lock(&pmeter->water_mutex);
	is_dry = s2mu106_pm_gpadc_dry_detector(pmeter);
	mutex_unlock(&pmeter->water_mutex);
	s2mu106_pm_set_gpadc_mode(pmeter, PM_MODE_NONE);
	msleep(500);

	if (is_dry) {
		s2mu106_pm_psy_get_property(pmeter->pdic_psy,
			(enum power_supply_property)POWER_SUPPLY_LSI_PROP_DRY_CHECK, &value);
		if (value.intval == false) {
			/* ret==false: Dry detected at CC */
			s2mu106_pm_dry_handler(pmeter);
		} else {
			is_dry = false;
		}
	}

exit:
	if (!is_dry) {
		s2mu106_pm_set_water_status(pmeter, PM_WATER_IDLE);
		cancel_delayed_work(&pmeter->water_work);
		schedule_delayed_work(&pmeter->water_work,
			msecs_to_jiffies(S2MU106_PM_DRY_TIMER_SEC * 1000));
	}
	__pm_relax(pmeter->water_work_ws);
}

static void s2mu106_pm_dry_handler(struct s2mu106_pmeter_data *pmeter)
{
	union power_supply_propval value;

	pr_info("%s\n", __func__);
	s2mu106_pm_set_water_status(pmeter, PM_DRY_IDLE);

	value.intval = false;
	s2mu106_pm_psy_set_property(pmeter->muic_psy,
		(enum power_supply_property)POWER_SUPPLY_LSI_PROP_WATER_STATUS, &value);
	s2mu106_pm_set_gpadc_mode(pmeter, PM_RMODE);
	msleep(100);
	s2mu106_pm_set_gpadc_hyst_lev(pmeter, HYST_LEV_VGPADC_DEFALUT);
	s2mu106_pm_mask_irq(pmeter, false, PM_TYPE_VGPADC);
	pmeter->water_work_call_cnt = 0;

	if (pmeter->is_pwr_off_water)
		pmeter->is_pwr_off_water = false;
}

static bool s2mu106_pm_gpadc_water_detector(struct s2mu106_pmeter_data *pmeter, int mode)
{
	int rgpadc = 0;
	bool ret = false;
	int i, res = 0;
	char str[MAX_BUF_SIZE] = {0, };
	size_t len = 0;
	int loop_cnt = PM_WATER_DET_CNT_LOOP;
	int threshold_cnt = pmeter->water_det_cnt[pmeter->water_sen];

	pr_info("%s\n", __func__);
	if (mode == PM_WATER_SALT) {
		loop_cnt = PM_SOURCE_WATER_DET_CNT_LOOP;
		threshold_cnt = PM_SOURCE_WATER_CNT;
	}

	for (i = 0; i < loop_cnt; i++) {
		if (S2MU106_PM_WATER_CHK_DELAY_MSEC < 20)
			usleep_range(S2MU106_PM_WATER_CHK_DELAY_MSEC * 1000,
				S2MU106_PM_WATER_CHK_DELAY_MSEC * 1000 + 100);
		else
			msleep(S2MU106_PM_WATER_CHK_DELAY_MSEC);

		rgpadc = s2mu106_pm_get_rgpadc(pmeter);
		if (rgpadc >= 1 && rgpadc <= S2MU106_PM_RWATER)
			res++;
		s2mu106_pm_append_sample(str, &len, rgpadc);

		s2mu106_pm_set_gpadc_mode(pmeter, PM_MODE_NONE);
		msleep(100);
		s2mu106_pm_set_gpadc_mode(pmeter, PM_RMODE);
	}

	pr_info("%s res:%d %s(kohm)\n", __func__, res, str);
	if (res >= threshold_cnt)
		ret = true;

	return ret;
}

static bool s2mu106_pm_gpadc_dry_detector(struct s2mu106_pmeter_data *pmeter)
{
	int rgpadc = 0, vgpadc = 0;
	bool ret = false;
	int i, r_res = 0, v_res = 0;
	char str1[MAX_BUF_SIZE] = {0, }, str2[MAX_BUF_SIZE] = {0, };
	size_t len1 = 0, len2 = 0;

	for (i = 0; i < PM_WATER_DET_CNT_LOOP; i++) {
		if (S2MU106_PM_WATER_CHK_DELAY_MSEC < 20)
			usleep_range(S2MU106_PM_WATER_CHK_DELAY_MSEC * 1000,
				S2MU106_PM_WATER_CHK_DELAY_MSEC * 1000 + 100);
		else
			msleep(S2MU106_PM_WATER_CHK_DELAY_MSEC);

		rgpadc = s2mu106_pm_get_rgpadc(pmeter);
		if (rgpadc >= S2MU106_PM_RDRY)
			r_res++;
		s2mu106_pm_append_sample(str1, &len1, rgpadc);

		s2mu106_pm_set_gpadc_mode(pmeter, PM_MODE_NONE);
		msleep(100);
		s2mu106_pm_set_gpadc_mode(pmeter, PM_RMODE);
	}

	pr_info("%s res:%d %s(kohm)\n", __func__, r_res, str1);
	if (r_res < pmeter->water_det_cnt[pmeter->water_sen])
		goto exit;

	s2mu106_pm_set_gpadc_mode(pmeter, PM_VMODE);
	msleep(200);
	for (i = 0; i < PM_WATER_DET_CNT_LOOP; i++) {
		msleep(20);
		vgpadc = s2mu106_pm_get_vgpadc(pmeter);
		if (vgpadc <= S2MU106_PM_VDRY) {
			v_res++;
		} else {
			s2mu106_pm_append_sample(str2, &len2, vgpadc);
			break;
		}
		s2mu106_pm_append_sample(str2, &len2, vgpadc);
	}

	pr_info("%s res:%d %s(mV)\n", __func__, v_res, str2);
	if (v_res >= pmeter->water_det_cnt[pmeter->water_sen])
		ret = true;
exit:
	s2mu106_pm_set_gpadc_mode(pmeter, PM_RMODE);

	return ret;
}

#if !IS_ENABLED(CONFIG_SEC_FACTORY)
static bool s2mu106_pm_gpadc_check_water(struct s2mu106_pmeter_data *pmeter)
{
	union power_supply_propval value = { .intval = -ENODEV };
	int ret = 0;

	pr_info("%s\n", __func__);
	value.intval = false;
	s2mu106_pm_psy_set_property(pmeter->pdic_psy,
		(enum power_supply_property)POWER_SUPPLY_LSI_PROP_USBPD_OPMODE, &value);
	s2mu106_pm_set_gpadc_mode(pmeter, PM_MODE_NONE);
	msleep(300);

	/* temp rid check */
	s2mu106_pm_psy_get_property(pmeter->pdic_psy,
		(enum power_supply_property)POWER_SUPPLY_LSI_PROP_POWER_ROLE, &value);
	if (value.intval == PD_RID) {
		value.intval = true;
		s2mu106_pm_psy_set_property(pmeter->pdic_psy,
			(enum power_supply_property)POWER_SUPPLY_LSI_PROP_USBPD_OPMODE, &value);
		return ret;
	}

	s2mu106_pm_set_gpadc_mode(pmeter, PM_RMODE);
	mutex_lock(&pmeter->water_mutex);
	ret = s2mu106_pm_gpadc_water_detector(pmeter, PM_WATER_FRESH);
	mutex_unlock(&pmeter->water_mutex);
	s2mu106_pm_psy_get_property(pmeter->pdic_psy,
		(enum power_supply_property)POWER_SUPPLY_LSI_PROP_POWER_ROLE, &value);
	if (ret && value.intval != PD_RID) {
		/* Water detected at gpadc */
		s2mu106_pm_set_gpadc_mode(pmeter, PM_MODE_NONE);
		msleep(500);
		s2mu106_pm_psy_get_property(pmeter->pdic_psy,
			(enum power_supply_property)POWER_SUPPLY_LSI_PROP_WATER_CHECK, &value);
		if (value.intval) {
			/* Water detected at CC */
			s2mu106_pm_water_handler(pmeter);
		} else {
			ret = false;
		}
		s2mu106_pm_set_gpadc_mode(pmeter, PM_RMODE);
	} else {
		value.intval = true;
		s2mu106_pm_psy_set_property(pmeter->pdic_psy,
			(enum power_supply_property)POWER_SUPPLY_LSI_PROP_USBPD_OPMODE, &value);
	}

	return ret;
}
#endif

static void s2mu106_pm_late_init_work(struct work_struct *work)
{
	struct s2mu106_pmeter_data *pmeter =
		container_of(work, struct s2mu106_pmeter_data, late_init_work.work);
#if !IS_ENABLED(CONFIG_SEC_FACTORY)
	int ret = 0;
#endif

	if (pmeter->removing)
		return;
	pr_info("%s dev_drv_version(%#x)\n", __func__, DEV_DRV_VERSION);
	if (!pmeter->pdic_psy)
		pmeter->pdic_psy = power_supply_get_by_name("s2mu106-usbpd");
	if (!pmeter->muic_psy)
		pmeter->muic_psy = power_supply_get_by_name("muic-manager");

	if (!pmeter->pdic_psy || !pmeter->muic_psy) {
		pr_info("%s waiting for pdic and muic power supplies\n", __func__);
		schedule_delayed_work(&pmeter->late_init_work,
			msecs_to_jiffies(1000));
		return;
	}

#if IS_ENABLED(CONFIG_SEC_FACTORY)
	s2mu106_pm_mask_irq(pmeter, true, PM_TYPE_VGPADC);
#else
	s2mu106_pm_set_gpadc_mode(pmeter, PM_RMODE);
	if (pmeter->irq_gpadc < 0) {
		int irq = pmeter->s2mu106->pdata->irq_base +
			S2MU106_PM_IRQ1_VGPADCUP;

		ret = request_threaded_irq(irq, NULL, s2mu106_pm_gpadc_isr,
				0, "gpadc-irq", pmeter);
		if (ret < 0) {
			pr_err("%s: Fail to request SYS in IRQ: %d: %d\n",
				__func__, irq, ret);
			schedule_delayed_work(&pmeter->late_init_work,
				msecs_to_jiffies(1000));
			return;
		}
		pmeter->irq_gpadc = irq;
	}
	s2mu106_pm_mask_irq(pmeter, false, PM_TYPE_VGPADC);
#endif
}

static void s2mu106_pm_pwr_off_chk_work(struct work_struct *work)
{
	struct s2mu106_pmeter_data *pmeter =
		container_of(work, struct s2mu106_pmeter_data, pwr_off_chk_work.work);
	int vchgin;

	if (pmeter->removing)
		return;
	vchgin = s2mu106_pm_get_vchgin(pmeter);
	pr_info("%s water_status(%s), vchgin(%d)\n", __func__,
		pm_water_status_str[pmeter->water_status], vchgin);

	if (!pmeter->muic_psy)
		pmeter->muic_psy = power_supply_get_by_name("muic-manager");
	if (!pmeter->muic_psy) {
		schedule_delayed_work(&pmeter->pwr_off_chk_work,
			msecs_to_jiffies(1000));
		return;
	}

	pmeter->is_pwr_off_water = true;
	s2mu106_pm_water_handler(pmeter);
}

#if !IS_ENABLED(CONFIG_SEC_FACTORY)
static irqreturn_t s2mu106_pm_gpadc_isr(int irq, void *data)
{
	struct s2mu106_pmeter_data *pmeter = data;
	int ret = 0;
	union power_supply_propval value = { .intval = -ENODEV };
	int code = 0, vchgin = 0;

	if (pmeter->removing)
		return IRQ_HANDLED;

	code = _s2mu106_pm_get_gpadc_code(pmeter);
	pr_info("%s gpadc interrupt: water_status(%s), code(%d)\n",
		__func__, pm_water_status_str[pmeter->water_status], code);
	ktime_get_real_ts64(&pmeter->last_gpadc_irq);

	vchgin = s2mu106_pm_get_vchgin(pmeter);
	if (code < 0 || IS_INVALID_CODE(code) || vchgin < 0 || IS_VCHGIN_IN(vchgin)) {
		pr_err("%s invalid code or vchgin(%d)\n", __func__, vchgin);
		goto skip;
	}

	s2mu106_pm_mask_irq(pmeter, true, PM_TYPE_VGPADC);
	s2mu106_pm_set_gpadc_hyst_lev(pmeter, HYST_LEV_VGPADC_MAX);
	if (pmeter->water_status == PM_DRY_IDLE) {
		s2mu106_pm_set_water_status(pmeter, PM_WATER_DETECTING);
		msleep(600);
		if (pmeter->is_pwr_off_water) {
			pr_info("%s(line:%d) is_pwr_off_water(%d)\n",
				__func__, __LINE__, pmeter->is_pwr_off_water);
			goto exit;
		} else if (pmeter->water_status == PM_WATER_IDLE) {
			/* water is already detected from cc src */
			goto skip;
		}

		s2mu106_pm_psy_get_property(pmeter->pdic_psy,
			(enum power_supply_property)POWER_SUPPLY_LSI_PROP_POWER_ROLE, &value);
		vchgin = s2mu106_pm_get_vchgin(pmeter);
		pr_info("%s vchgin(%d) pd_role(%d)\n", __func__, vchgin, value.intval);

		if (vchgin >= 0 && IS_VBUS_LOW(vchgin) &&
				(value.intval == PD_SINK || value.intval == PD_DETACH)) {
			msleep(50);
			if (pmeter->is_pwr_off_water) {
				pr_info("%s(line:%d) is_pwr_off_water(%d)\n",
					__func__, __LINE__, pmeter->is_pwr_off_water);
				goto exit;
			}
			ret = s2mu106_pm_gpadc_check_water(pmeter);
		} else {
			ret = false;
		}

		if (!ret)
			s2mu106_pm_set_water_status(pmeter, PM_DRY_IDLE);
	}

exit:
	s2mu106_pm_set_gpadc_hyst_lev(pmeter, HYST_LEV_VGPADC_DEFALUT);
	s2mu106_pm_mask_irq(pmeter, false, PM_TYPE_VGPADC);
skip:
	return IRQ_HANDLED;
}
#endif

static int s2mu106_pm_water_init(struct s2mu106_pmeter_data *pmeter)
{
	int ret;

	INIT_DELAYED_WORK(&pmeter->late_init_work, s2mu106_pm_late_init_work);
	INIT_DELAYED_WORK(&pmeter->pwr_off_chk_work, s2mu106_pm_pwr_off_chk_work);
	INIT_DELAYED_WORK(&pmeter->water_work, s2mu106_pm_water_work);
	mutex_init(&pmeter->water_mutex);
	pmeter->water_work_ws = wakeup_source_register(pmeter->dev, "water_work");
	if (!pmeter->water_work_ws)
		return -ENOMEM;

	pmeter->water_status = PM_DRY_IDLE;
	pmeter->water_sen = PM_WATER_SEN_MIDDLE;
	pmeter->water_det_cnt[PM_WATER_SEN_LOW] = PM_WATER_DET_CNT_SEN_LOW;
	pmeter->water_det_cnt[PM_WATER_SEN_MIDDLE] = PM_WATER_DET_CNT_SEN_MIDDLE;
	pmeter->water_det_cnt[PM_WATER_SEN_HIGH] = PM_WATER_DET_CNT_SEN_HIGH;
	pmeter->water_work_call_cnt = 0;
	pmeter->is_pwr_off_water = false;

	ret = s2mu106_pm_mask_irq(pmeter, true, PM_TYPE_VGPADC);
	if (ret)
		return ret;
	return s2mu106_pm_enable(pmeter, CONTINUOUS_MODE, PM_TYPE_VGPADC);
}
#endif

static void s2mu106_pm_notify_vchgin(const char *name, int property, int value)
{
	struct power_supply *psy;
	union power_supply_propval propval;
	int ret;

	psy = power_supply_get_by_name(name);
	if (!psy)
		return;
	propval.intval = value;
	ret = power_supply_set_property(psy, (enum power_supply_property)property,
			&propval);
	if (ret)
		pr_debug("%s: failed to set property %d: %d\n", name, property, ret);
	power_supply_put(psy);
}

static irqreturn_t s2mu106_vchgin_isr(int irq, void *data)
{
	struct s2mu106_pmeter_data *pmeter = data;
	int voltage;

	voltage = s2mu106_pm_get_vchgin(pmeter);
	if (voltage < 0)
		return IRQ_HANDLED;

	s2mu106_pm_notify_vchgin("muic-manager",
		POWER_SUPPLY_LSI_PROP_PM_VCHGIN, voltage);
	if (voltage >= VOLTAGE_9V) {
		s2mu106_pm_notify_vchgin("s2mu106-charger",
			POWER_SUPPLY_LSI_PROP_PM_VCHGIN, 1);
	} else if (voltage >= VOLTAGE_6P9V) {
		s2mu106_pm_notify_vchgin("s2mu106-charger",
			POWER_SUPPLY_LSI_PROP_PM_VCHGIN, 2);
	} else if (voltage <= VOLTAGE_5V) {
		s2mu106_pm_notify_vchgin("s2mu106-charger",
			POWER_SUPPLY_LSI_PROP_PM_VCHGIN, 0);
	}

	return IRQ_HANDLED;
}

static const struct of_device_id s2mu106_pmeter_match_table[] = {
	{ .compatible = "samsung,s2mu106-pmeter",},
	{},
};
MODULE_DEVICE_TABLE(of, s2mu106_pmeter_match_table);

static int s2mu106_powermeter_initial(struct s2mu106_pmeter_data *pmeter)
{
	static const enum pm_type types[] = {
		PM_TYPE_VCHGIN, PM_TYPE_VCC1, PM_TYPE_VCC2, PM_TYPE_VWCIN,
		PM_TYPE_IWCIN, PM_TYPE_ICHGIN, PM_TYPE_ITX, PM_TYPE_VSYS,
	};
	int i, ret;

	for (i = 0; i < ARRAY_SIZE(types); i++) {
		ret = s2mu106_pm_enable(pmeter, CONTINUOUS_MODE, types[i]);
		if (ret)
			return ret;
	}

	/* VCHGIN diff interrupt 2560 mV */
	return s2mu106_update_reg(pmeter->i2c, S2MU106_PM_HYST_LEVEL1,
			HYST_LEV_VCHGIN_2560mV << HYST_LEV_VCHGIN_SHIFT,
			HYST_LEV_VCHGIN_MASK);
}

static int s2mu106_pmeter_probe(struct platform_device *pdev)
{
	struct s2mu106_dev *s2mu106 = dev_get_drvdata(pdev->dev.parent);
	struct s2mu106_pmeter_data *pmeter;
	struct power_supply_config psy_cfg = {};
	int ret = 0;

	pr_info("%s:[BATT] S2MU106 Power meter driver probe\n", __func__);
	if (!s2mu106)
		return -ENODEV;
	pmeter = kzalloc(sizeof(struct s2mu106_pmeter_data), GFP_KERNEL);
	if (!pmeter)
		return -ENOMEM;

	pmeter->dev = &pdev->dev;
	pmeter->i2c = s2mu106->muic; /* share the i2c slave address with MUIC */
	pmeter->s2mu106_pdata = s2mu106->pdata;
	pmeter->irq_vchgin = -ENOENT;
	pmeter->irq_gpadc = -ENOENT;
	mutex_init(&pmeter->pmeter_mutex);
	platform_set_drvdata(pdev, pmeter);

	pmeter->psy_pm_desc.name = "s2mu106-pmeter";
	pmeter->psy_pm_desc.type = POWER_SUPPLY_TYPE_UNKNOWN;
	pmeter->psy_pm_desc.get_property = s2mu106_pm_get_property;
	pmeter->psy_pm_desc.set_property = s2mu106_pm_set_property;
	pmeter->psy_pm_desc.property_is_writeable = s2mu106_pm_property_is_writeable;
	pmeter->psy_pm_desc.properties = s2mu106_pmeter_props;
	pmeter->psy_pm_desc.num_properties = ARRAY_SIZE(s2mu106_pmeter_props);
	psy_cfg.drv_data = pmeter;

#if IS_ENABLED(CONFIG_ERD_S2MU106_TYPEC_WATER)
	pmeter->s2mu106 = s2mu106;
	ret = s2mu106_pm_water_init(pmeter);
	if (ret)
		goto err_water_init;
#endif
	pmeter->psy_pm = power_supply_register(&pdev->dev, &pmeter->psy_pm_desc, &psy_cfg);
	if (IS_ERR(pmeter->psy_pm)) {
		pr_err("%s: Failed to register psy_pm\n", __func__);
		ret = PTR_ERR(pmeter->psy_pm);
		goto err_power_supply_register;
	}

	pmeter->irq_vchgin = s2mu106->pdata->irq_base + S2MU106_PM_IRQ1_VCHGINUP;
	ret = request_threaded_irq(pmeter->irq_vchgin, NULL,
			s2mu106_vchgin_isr, 0, "vchgin-irq", pmeter);
	if (ret < 0) {
		pr_err("%s: Fail to request SYS in IRQ: %d: %d\n",
			__func__, pmeter->irq_vchgin, ret);
		pmeter->irq_vchgin = -ENOENT;
		goto err_request_vchgin_irq;
	}

	ret = s2mu106_powermeter_initial(pmeter);
	if (ret)
		goto err_initial;

	pr_info("%s:[BATT] S2MU106 pmeter driver loaded OK\n", __func__);
	return 0;

err_initial:
err_request_vchgin_irq:
	if (pmeter->irq_vchgin >= 0)
		free_irq(pmeter->irq_vchgin, pmeter);
	power_supply_unregister(pmeter->psy_pm);
	goto err_cleanup;

err_power_supply_register:
#if IS_ENABLED(CONFIG_ERD_S2MU106_TYPEC_WATER)
err_water_init:
#endif
err_cleanup:
	mutex_lock(&pmeter->pmeter_mutex);
	pmeter->removing = true;
	mutex_unlock(&pmeter->pmeter_mutex);
#if IS_ENABLED(CONFIG_ERD_S2MU106_TYPEC_WATER)
	cancel_delayed_work_sync(&pmeter->late_init_work);
	cancel_delayed_work_sync(&pmeter->pwr_off_chk_work);
	cancel_delayed_work_sync(&pmeter->water_work);
	if (pmeter->irq_gpadc >= 0)
		free_irq(pmeter->irq_gpadc, pmeter);
	wakeup_source_unregister(pmeter->water_work_ws);
	mutex_destroy(&pmeter->water_mutex);
	if (pmeter->pdic_psy)
		power_supply_put(pmeter->pdic_psy);
	if (pmeter->muic_psy)
		power_supply_put(pmeter->muic_psy);
#endif
	platform_set_drvdata(pdev, NULL);
	mutex_destroy(&pmeter->pmeter_mutex);
	kfree(pmeter);

	return ret;
}

static int s2mu106_pmeter_remove(struct platform_device *pdev)
{
	struct s2mu106_pmeter_data *pmeter = platform_get_drvdata(pdev);

	if (!pmeter)
		return 0;
	mutex_lock(&pmeter->pmeter_mutex);
	pmeter->removing = true;
	mutex_unlock(&pmeter->pmeter_mutex);

#if IS_ENABLED(CONFIG_ERD_S2MU106_TYPEC_WATER)
	cancel_delayed_work_sync(&pmeter->late_init_work);
	cancel_delayed_work_sync(&pmeter->pwr_off_chk_work);
	cancel_delayed_work_sync(&pmeter->water_work);
	if (pmeter->irq_gpadc >= 0)
		free_irq(pmeter->irq_gpadc, pmeter);
	wakeup_source_unregister(pmeter->water_work_ws);
	mutex_destroy(&pmeter->water_mutex);
	if (pmeter->pdic_psy)
		power_supply_put(pmeter->pdic_psy);
	if (pmeter->muic_psy)
		power_supply_put(pmeter->muic_psy);
#endif
	free_irq(pmeter->irq_vchgin, pmeter);
	power_supply_unregister(pmeter->psy_pm);
	mutex_destroy(&pmeter->pmeter_mutex);
	platform_set_drvdata(pdev, NULL);
	kfree(pmeter);

	return 0;
}

#if IS_ENABLED(CONFIG_PM) && IS_ENABLED(CONFIG_ERD_S2MU106_TYPEC_WATER)
static int s2mu106_pmeter_suspend(struct device *dev)
{
	struct s2mu106_pmeter_data *pmeter = dev_get_drvdata(dev);

	pr_info("%s %s\n", __func__, pm_water_status_str[pmeter->water_status]);
	if (pmeter->water_status == PM_WATER_IDLE)
		cancel_delayed_work_sync(&pmeter->water_work);

	return 0;
}

static int s2mu106_pmeter_resume(struct device *dev)
{
	struct s2mu106_pmeter_data *pmeter = dev_get_drvdata(dev);

	pr_info("%s %s\n", __func__, pm_water_status_str[pmeter->water_status]);
	if (pmeter->water_status == PM_WATER_IDLE) {
		cancel_delayed_work(&pmeter->water_work);
		schedule_delayed_work(&pmeter->water_work,
			msecs_to_jiffies(PM_WATER_WORK_RESUME_ITV));
	}

	return 0;
}
#else
#define s2mu106_pmeter_suspend NULL
#define s2mu106_pmeter_resume NULL
#endif

static void s2mu106_pmeter_shutdown(struct platform_device *pdev)
{
	struct s2mu106_pmeter_data *pmeter = platform_get_drvdata(pdev);

	pr_info("%s: S2MU106 PowerMeter driver shutdown\n", __func__);
#if IS_ENABLED(CONFIG_ERD_S2MU106_TYPEC_WATER)
	cancel_delayed_work_sync(&pmeter->late_init_work);
	cancel_delayed_work_sync(&pmeter->pwr_off_chk_work);
	cancel_delayed_work_sync(&pmeter->water_work);
	s2mu106_pm_mask_irq(pmeter, true, PM_TYPE_VGPADC);
	s2mu106_pm_set_gpadc_hyst_lev(pmeter, HYST_LEV_VGPADC_DEFALUT);
	s2mu106_pm_set_gpadc_en(pmeter, false);
#endif
	s2mu106_pm_write_reg(pmeter, S2MU106_PM_REQ_BOX_CO1, 0);
	s2mu106_pm_write_reg(pmeter, S2MU106_PM_REQ_BOX_CO2, 0);
}

static SIMPLE_DEV_PM_OPS(s2mu106_pmeter_pm_ops, s2mu106_pmeter_suspend,
		s2mu106_pmeter_resume);

static struct platform_driver s2mu106_pmeter_driver = {
	.driver         = {
		.name   = "s2mu106-powermeter",
		.owner  = THIS_MODULE,
		.of_match_table = s2mu106_pmeter_match_table,
		.pm     = &s2mu106_pmeter_pm_ops,
	},
	.probe          = s2mu106_pmeter_probe,
	.remove         = s2mu106_pmeter_remove,
	.shutdown       = s2mu106_pmeter_shutdown,
};

static int __init s2mu106_pmeter_init(void)
{
	int ret;

	pr_info("%s\n", __func__);
	ret = platform_driver_register(&s2mu106_pmeter_driver);

	return ret;
}
subsys_initcall(s2mu106_pmeter_init);

static void __exit s2mu106_pmeter_exit(void)
{
	platform_driver_unregister(&s2mu106_pmeter_driver);
}
module_exit(s2mu106_pmeter_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("Samsung Electronics");
MODULE_DESCRIPTION("PowerMeter driver for S2MU106");
