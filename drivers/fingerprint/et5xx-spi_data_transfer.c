/*
 * Copyright (C) 2020 Samsung Electronics. All rights reserved.
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * version 2 as published by the Free Software Foundation.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 */

#include <linux/kernel.h>
#include <linux/uaccess.h>
#include <linux/delay.h>
#include <linux/gpio.h>

#include "et5xx.h"

int et5xx_spi_sync(struct et5xx_data *etspi, int len)
{
	int retval;
	struct spi_message m;
	struct spi_transfer xfer = {
		.tx_buf		= etspi->buf,
		.rx_buf		= etspi->buf,
		.len		= len,
	};

	if (!etspi->spi || !etspi->buf || len <= 0 ||
			(unsigned int)len > etspi->bufsiz)
		return -EINVAL;

	spi_message_init(&m);
	spi_message_add_tail(&xfer, &m);
	retval = spi_sync(etspi->spi, &m);

	if (retval < 0)
		pr_err("error retval = %d\n", retval);

	return retval;
}

#ifndef ENABLE_SENSORS_FPRINT_SECURE
static int et5xx_transfer_length(struct et5xx_data *etspi, u32 len,
		u32 header_len, bool pad, u32 *transfer_len)
{
	u32 total, remainder, padding;

	if (!etspi->buf || !etspi->bufsiz || header_len > etspi->bufsiz ||
			len == 0 || len > etspi->bufsiz - header_len)
		return -EINVAL;

	total = len + header_len;
	if (pad && total >= LARGE_SPI_TRANSFER_BUFFER) {
		remainder = total % DIVISION_OF_IMAGE;
		if (remainder) {
			padding = DIVISION_OF_IMAGE - remainder;
			if (padding > etspi->bufsiz - total)
				return -EINVAL;
			total += padding;
		}
	}

	*transfer_len = total;
	return 0;
}
#endif

int et5xx_io_burst_write_register(struct et5xx_data *etspi,
		struct egis_ioc_transfer *ioc)
{
#ifdef ENABLE_SENSORS_FPRINT_SECURE
	return 0;
#else
	int retval;
	u32 spi_len;

	retval = et5xx_transfer_length(etspi, ioc->len, 1, false, &spi_len);
	if (retval)
		return retval;

	memset(etspi->buf, 0, spi_len);
	etspi->buf[0] = OP_REG_W_C;
	if (copy_from_user(etspi->buf + 1, ioc->tx_buf, ioc->len)) {
		pr_err("buffer copy_from_user fail\n");
		return -EFAULT;
	}
	pr_debug("tx_buf = %p op = %x reg = %x, len = %u\n",
			ioc->tx_buf, *etspi->buf, *(etspi->buf + 1), spi_len);
	retval = et5xx_spi_sync(etspi, spi_len);

	if (retval < 0)
		pr_err("error retval = %d\n", retval);

	return retval;
#endif
}

int et5xx_io_burst_write_register_backward(struct et5xx_data *etspi,
		struct egis_ioc_transfer *ioc)
{
#ifdef ENABLE_SENSORS_FPRINT_SECURE
	return 0;
#else
	int retval;
	u32 spi_len;

	retval = et5xx_transfer_length(etspi, ioc->len, 1, false, &spi_len);
	if (retval)
		return retval;

	memset(etspi->buf, 0, spi_len);
	etspi->buf[0] = OP_REG_W_C_BW;
	if (copy_from_user(etspi->buf + 1, ioc->tx_buf, ioc->len)) {
		pr_err("buffer copy_from_user fail\n");
		return -EFAULT;
	}
	pr_debug("tx_buf = %p op = %x reg = %x, len = %u\n",
			ioc->tx_buf, *etspi->buf, *(etspi->buf + 1), spi_len);
	retval = et5xx_spi_sync(etspi, spi_len);

	if (retval < 0)
		pr_err("error retval = %d\n", retval);

	return retval;
#endif
}

int et5xx_io_burst_read_register(struct et5xx_data *etspi,
		struct egis_ioc_transfer *ioc)
{
#ifdef ENABLE_SENSORS_FPRINT_SECURE
	return 0;
#else
	int retval;
	u32 spi_len;

	retval = et5xx_transfer_length(etspi, ioc->len, 2, false, &spi_len);
	if (retval)
		return retval;

	memset(etspi->buf, 0, spi_len);
	etspi->buf[0] = OP_REG_R_C;
	if (copy_from_user(etspi->buf + 1, ioc->tx_buf, 1)) {
		pr_err("buffer copy_from_user fail\n");
		return -EFAULT;
	}
	pr_debug("tx_buf = %p op = %x reg = %x, len = %u\n",
			ioc->tx_buf, *etspi->buf, *(etspi->buf + 1), spi_len);
	retval = et5xx_spi_sync(etspi, spi_len);

	if (retval < 0) {
		pr_err("error retval = %d\n", retval);
		return retval;
	}

	if (copy_to_user(ioc->rx_buf, etspi->buf + 2, ioc->len)) {
		pr_err("buffer copy_to_user fail\n");
		return -EFAULT;
	}

	return retval;
#endif
}

int et5xx_io_burst_read_register_backward(struct et5xx_data *etspi,
		struct egis_ioc_transfer *ioc)
{
#ifdef ENABLE_SENSORS_FPRINT_SECURE
	return 0;
#else
	int retval;
	u32 spi_len;

	retval = et5xx_transfer_length(etspi, ioc->len, 2, false, &spi_len);
	if (retval)
		return retval;

	memset(etspi->buf, 0, spi_len);
	etspi->buf[0] = OP_REG_R_C_BW;
	if (copy_from_user(etspi->buf + 1, ioc->tx_buf, 1)) {
		pr_err("buffer copy_from_user fail\n");
		return -EFAULT;
	}
	pr_debug("tx_buf = %p op = %x reg = %x, len = %u\n",
			ioc->tx_buf, *etspi->buf, *(etspi->buf + 1), spi_len);
	retval = et5xx_spi_sync(etspi, spi_len);

	if (retval < 0) {
		pr_err("error retval = %d\n", retval);
		return retval;
	}

	if (copy_to_user(ioc->rx_buf, etspi->buf + 2, ioc->len)) {
		pr_err("buffer copy_to_user fail\n");
		return -EFAULT;
	}

	return retval;
#endif
}

/* Read io register */
int et5xx_io_read_register(struct et5xx_data *etspi,
		const u8 __user *addr, u8 __user *buf)
{
#ifdef ENABLE_SENSORS_FPRINT_SECURE
	return 0;
#else
	int retval;
	u32 spi_len;

	retval = et5xx_transfer_length(etspi, 1, 2, false, &spi_len);
	if (retval)
		return retval;

	if (copy_from_user(etspi->buf + 1, addr, 1)) {
		pr_err("buffer copy_from_user fail\n");
		return -EFAULT;
	}
	etspi->buf[0] = OP_REG_R;
	etspi->buf[2] = 0x00;
	retval = et5xx_spi_sync(etspi, spi_len);

	if (retval < 0) {
		pr_err("read data error retval = %d\n", retval);
		return retval;
	}

	pr_debug("addr = %p val = %x\n", addr, etspi->buf[2]);

	if (copy_to_user(buf, etspi->buf + 2, 1)) {
		pr_err("buffer copy_to_user fail\n");
		return -EFAULT;
	}

	return retval;
#endif
}

/* Write data to register */
int et5xx_io_write_register(struct et5xx_data *etspi,
		const u8 __user *buf)
{
#ifdef ENABLE_SENSORS_FPRINT_SECURE
	return 0;
#else
	int retval;
	u32 spi_len;

	retval = et5xx_transfer_length(etspi, 2, 1, false, &spi_len);
	if (retval)
		return retval;

	if (copy_from_user(etspi->buf + 1, buf, 2)) {
		pr_err("buffer copy_from_user fail\n");
		return -EFAULT;
	}

	pr_debug("addr = %x data = %x\n", etspi->buf[1], etspi->buf[2]);

	etspi->buf[0] = OP_REG_W;
	retval = et5xx_spi_sync(etspi, spi_len);

	if (retval < 0)
		pr_err("read data error retval = %d\n", retval);

	return retval;
#endif
}

int et5xx_write_register(struct et5xx_data *etspi, u8 addr, u8 buf)
{
#ifdef ENABLE_SENSORS_FPRINT_SECURE
	return 0;
#else
	int retval;

	mutex_lock(&etspi->buf_lock);
	etspi->bufsiz = ET5XX_BUFSIZ;
	if (etspi->buf == NULL)
		etspi->buf = kmalloc(etspi->bufsiz, GFP_KERNEL);
	if (etspi->buf == NULL) {
		retval = -ENOMEM;
		goto end;
	}

	etspi->buf[0] = OP_REG_W;
	etspi->buf[1] = addr;
	etspi->buf[2] = buf;
	retval = et5xx_spi_sync(etspi, 3);

	if (retval == 0)
		pr_debug("address = %x\n", addr);
	else
		pr_err("read data error retval = %d\n", retval);

	if (etspi->users == 0) {
		kfree(etspi->buf);
		etspi->buf = NULL;
	}
end:
	mutex_unlock(&etspi->buf_lock);
	return retval;
#endif
}

int et5xx_read_register(struct et5xx_data *etspi, u8 addr, u8 *buf)
{
#ifdef ENABLE_SENSORS_FPRINT_SECURE
	return 0;
#else
	int retval;

	mutex_lock(&etspi->buf_lock);
	etspi->bufsiz = ET5XX_BUFSIZ;
	if (etspi->buf == NULL)
		etspi->buf = kmalloc(etspi->bufsiz, GFP_KERNEL);
	if (etspi->buf == NULL) {
		retval = -ENOMEM;
		goto end;
	}

	etspi->buf[0] = OP_REG_R;
	etspi->buf[1] = addr;
	etspi->buf[2] = 0x00;
	retval = et5xx_spi_sync(etspi, 3);

	if (retval == 0) {
		*buf = etspi->buf[2];
		pr_debug("address = %x result = %x %x\n", addr, etspi->buf[1], etspi->buf[2]);
	} else {
		pr_err("read data error retval = %d\n", retval);
	}
	if (etspi->users == 0) {
		kfree(etspi->buf);
		etspi->buf = NULL;
	}
end:
	mutex_unlock(&etspi->buf_lock);
	return retval;
#endif
}

int et5xx_io_nvm_read(struct et5xx_data *etspi, struct egis_ioc_transfer *ioc)
{
#ifdef ENABLE_SENSORS_FPRINT_SECURE
	return 0;
#else
	int retval;
	u32 spi_len, alignment;
	u8 addr; /* nvm logical address */

	if (ioc->len == 0)
		return -EINVAL;
	if (copy_from_user(&addr, ioc->tx_buf, 1)) {
		pr_err("buffer copy_from_user fail\n");
		return -EFAULT;
	}
	if (addr >= MAX_NVM_LEN || ioc->len > MAX_NVM_LEN - addr)
		return -EINVAL;

	/* Preserve the sensor's NVM word-alignment and odd-address padding. */
	alignment = (ioc->len & 1U) ? 1U : ((addr & 1U) ? 2U : 0U);
	retval = et5xx_transfer_length(etspi, ioc->len, 3 + alignment,
			true, &spi_len);
	if (retval)
		return retval;

	etspi->buf[0] = OP_NVM_RE;
	etspi->buf[1] = 0x00;
	retval = et5xx_spi_sync(etspi, 2);
	if (retval < 0) {
		pr_err("nvm enable error retval = %d\n", retval);
		return retval;
	}

	usleep_range(10, 50);

	etspi->buf[0] = OP_NVM_ON_R;
	etspi->buf[1] = ((addr % 2) ? (addr - 1) : addr) / 2;

	pr_debug("logical addr(%x) len(%u) xfer.rx_buf(%p), etspi->buf(%p)\n",
			addr, ioc->len, ioc->rx_buf, etspi->buf);
	retval = et5xx_spi_sync(etspi, spi_len);

	if (retval < 0) {
		pr_err("error retval = %d\n", retval);
		return retval;
	}

	if (copy_to_user(ioc->rx_buf, etspi->buf + 3, ioc->len)) {
		pr_err("buffer copy_to_user fail\n");
		return -EFAULT;
	}

	return retval;
#endif
}

int et5xx_nvm_read(struct et5xx_data *etspi, struct egis_ioc_transfer *ioc)
{
#ifdef ENABLE_SENSORS_FPRINT_SECURE
	return 0;
#else
	return et5xx_io_nvm_read(etspi, ioc);
#endif
}

int et5xx_io_nvm_write(struct et5xx_data *etspi, struct egis_ioc_transfer *ioc)
{
#ifdef ENABLE_SENSORS_FPRINT_SECURE
	return 0;
#else
	int retval;
	u32 i, j, data_len, len;
	u8 buf[MAX_NVM_LEN + 1];
	u8 addr; /* nvm physical addr */

	if (ioc->len < 2 || ioc->len > MAX_NVM_LEN + 1)
		return -EINVAL;
	if (!etspi->buf || etspi->bufsiz < NVM_WRITE_LENGTH)
		return -EINVAL;
	if (copy_from_user(buf, ioc->tx_buf, ioc->len)) {
		pr_err("buffer copy_from_user fail\n");
		return -EFAULT;
	}

	data_len = ioc->len - 1;
	if (buf[0] >= MAX_NVM_LEN || data_len > MAX_NVM_LEN - buf[0])
		return -EINVAL;
	if ((buf[0] % 2) || (data_len % 2)) {
		pr_err("can't handle address alignment issue. %d %u\n",
				buf[0], ioc->len);
		return -EINVAL;
	}

	len = data_len / 2;
	etspi->buf[0] = OP_NVM_WE;
	etspi->buf[1] = 0x00;
	retval = et5xx_spi_sync(etspi, 2);
	if (retval < 0) {
		pr_err("nvm enable error retval = %d\n", retval);
		return retval;
	}

	usleep_range(10, 50);

	pr_debug("tx_buf(%p) len(%u)\n", ioc->tx_buf, ioc->len);
	for (i = 0, addr = buf[0] / 2; i < len; i++) {
		etspi->buf[0] = OP_NVM_ON_W;
		etspi->buf[1] = addr++;
		etspi->buf[2] = buf[i * 2 + 1];
		etspi->buf[3] = buf[i * 2 + 2];
		memset(etspi->buf + 4, 1, NVM_WRITE_LENGTH - 4);

		pr_debug("write transaction (%u): %x %x %x %x\n",
				i, etspi->buf[0], etspi->buf[1], etspi->buf[2], etspi->buf[3]);
		retval = et5xx_spi_sync(etspi, NVM_WRITE_LENGTH);

		if (retval < 0) {
			pr_err("error retval = %d\n", retval);
			return retval;
		}
		for (j = 0; j < NVM_WRITE_LENGTH - 4; j++) {
			if (etspi->buf[4 + j] == 0) {
				pr_debug("nvm write ready(%u)\n", j);
				break;
			}
			if (j == NVM_WRITE_LENGTH - 5) {
				pr_err("nvm write fail(timeout)\n");
				return -EIO;
			}
		}
	}

	return retval;
#endif
}

int et5xx_io_nvm_off(struct et5xx_data *etspi, struct egis_ioc_transfer *ioc)
{
#ifdef ENABLE_SENSORS_FPRINT_SECURE
	return 0;
#else
	int retval;

	if (!etspi->buf || etspi->bufsiz < 2)
		return -EINVAL;

	etspi->buf[0] = OP_NVM_OFF;
	etspi->buf[1] = 0x00;
	retval = et5xx_spi_sync(etspi, 2);

	if (retval == 0)
		pr_debug("nvm disabled\n");
	else
		pr_err("nvm disable error retval = %d\n", retval);

	return retval;
#endif
}

int et5xx_io_vdm_read(struct et5xx_data *etspi, struct egis_ioc_transfer *ioc)
{
#ifdef ENABLE_SENSORS_FPRINT_SECURE
	return 0;
#else
	int retval;
	u32 spi_len;

	retval = et5xx_transfer_length(etspi, ioc->len, 1, true, &spi_len);
	if (retval)
		return retval;

	pr_debug("len = %u, xfer.len = %u, buf = %p, rx_buf = %p\n",
			ioc->len, spi_len, etspi->buf, ioc->rx_buf);

	memset(etspi->buf, 0, spi_len);
	etspi->buf[0] = OP_VDM_R;
	retval = et5xx_spi_sync(etspi, spi_len);

	if (retval < 0) {
		pr_err("read data error retval = %d\n", retval);
		return retval;
	}

	if (copy_to_user(ioc->rx_buf, etspi->buf + 1, ioc->len)) {
		pr_err("buffer copy_to_user fail\n");
		retval = -EFAULT;
	}

	return retval;
#endif
}

int et5xx_io_vdm_write(struct et5xx_data *etspi, struct egis_ioc_transfer *ioc)
{
#ifdef ENABLE_SENSORS_FPRINT_SECURE
	return 0;
#else
	int retval;
	u32 spi_len;

	retval = et5xx_transfer_length(etspi, ioc->len, 1, true, &spi_len);
	if (retval)
		return retval;

	memset(etspi->buf, 0, spi_len);
	if (copy_from_user(etspi->buf + 1, ioc->tx_buf, ioc->len)) {
		pr_err("buffer copy_from_user fail\n");
		return -EFAULT;
	}

	pr_debug("len = %u, xfer.len = %u, buf = %p, tx_buf = %p\n",
			ioc->len, spi_len, etspi->buf, ioc->tx_buf);

	etspi->buf[0] = OP_VDM_W;
	retval = et5xx_spi_sync(etspi, spi_len);

	if (retval < 0)
		pr_err("read data error retval = %d\n", retval);

	return retval;
#endif
}

int et5xx_io_get_frame(struct et5xx_data *etspi, u8 __user *fr, u32 size)
{
#ifdef ENABLE_SENSORS_FPRINT_SECURE
	return 0;
#else
	int retval;
	u32 spi_len;

	retval = et5xx_transfer_length(etspi, size, 1, true, &spi_len);
	if (retval)
		return retval;

	pr_debug("size = %u, xfer.len = %u, buf = %p, fr = %p\n",
			size, spi_len, etspi->buf, fr);

	memset(etspi->buf, 0, spi_len);
	etspi->buf[0] = OP_IMG_R;
	retval = et5xx_spi_sync(etspi, spi_len);

	if (retval < 0) {
		pr_err("read data error retval = %d\n", retval);
		return retval;
	}

	if (copy_to_user(fr, etspi->buf + 1, size)) {
		pr_err("buffer copy_to_user fail\n");
		retval = -EFAULT;
	}

	return retval;
#endif
}
