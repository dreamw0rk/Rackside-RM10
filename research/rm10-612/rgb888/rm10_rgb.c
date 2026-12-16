// SPDX-License-Identifier: GPL-2.0
/* RC2.4 single-board lab only. The built-in bridge has a UYVY-only
 * set_fmt. Keep its IRQ, HPD, regulators, media graph and ops intact.
 * Use the driver's real type, mutex and client ownership, no register
 * offsets or driver rebinding. The host has to verify the exact build
 * and stop all stream owners first. No XDATA writes in this module. */
#include "lt_state.h"
#include <linux/utsname.h>
static bool reset_bridge;
module_param(reset_bridge, bool, 0400);
static bool wide;
module_param(wide, bool, 0400);
static bool active;
module_param(active, bool, 0400);
static struct device *bridge;
static struct v4l2_subdev *owned;

static int read_type(struct i2c_client *cl)
{
	u8 bank[] = {0xff, 0x80}, on[] = {0xee, 1}, off[] = {0xee, 0};
	u8 c2[] = {0xff, 0xc2}, reg = 0x12, data[6] = {};
#define WR(x) { .addr = cl->addr, .len = sizeof(x), .buf = x }
	struct i2c_msg msgs[] = {
		WR(bank), WR(on), WR(c2),
		{ .addr = cl->addr, .len = 1, .buf = &reg },
		{ .addr = cl->addr, .flags = I2C_M_RD, .len = sizeof(data), .buf = data },
		WR(bank), WR(off)
	};
#undef WR
	int n = i2c_transfer(cl->adapter, msgs, ARRAY_SIZE(msgs));
	if (n != ARRAY_SIZE(msgs)) {
		i2c_transfer(cl->adapter, msgs + 5, 2);
		return -EIO;
	}
	return (data[0] == 0x24 && data[5] == 0x26) ? 0 : -EPROTO;
}

static int set_mode(bool restore)
{
	struct i2c_client *cl = i2c_verify_client(bridge);
	struct lt6911c_state *st;
	struct v4l2_subdev *sd;
	int ret = -ENODEV;

	device_lock(bridge);
	if (!cl || !bridge->driver || strcmp(bridge->driver->name, "LT6911C") ||
	    !of_device_is_compatible(bridge->of_node, "lontium,lt6911c") ||
	    cl->addr != 0x2b || cl->adapter->nr != 1)
		goto unlock;
	sd = i2c_get_clientdata(cl);
	if (!sd || (restore && sd != owned) || sd->dev != bridge ||
	    strcmp(sd->name, "m00_f_LT6911C 1-002b"))
		goto unlock;
	st = container_of(sd, struct lt6911c_state, sd);
	if (st->i2c_client != cl || st->bus.num_data_lanes != 4 ||
	    sd->ctrl_handler != &st->hdl)
		goto unlock;

	mutex_lock(&st->confctl_mutex);
	if (reset_bridge && !restore) {
        /* Repeat the bound driver's reset sequence, only for the HDMI
         * chip, if a failed lock left the normal CSI transmitter idle. */
        if (active || !st->reset_gpio || IS_ERR(st->reset_gpio) ||
            st->mbus_fmt_code != MEDIA_BUS_FMT_UYVY8_2X8) {
            ret = -EINVAL;
        } else {
            gpiod_set_value_cansleep(st->reset_gpio, 0);
            usleep_range(2000, 2100);
            gpiod_set_value_cansleep(st->reset_gpio, 1);
            msleep(121);
            gpiod_set_value_cansleep(st->reset_gpio, 0);
            ret = 0;
        }
	} else if (restore) {
		if (st->mbus_fmt_code == MEDIA_BUS_FMT_RGB888_1X24)
			st->mbus_fmt_code = MEDIA_BUS_FMT_UYVY8_2X8;
		ret = st->mbus_fmt_code == MEDIA_BUS_FMT_UYVY8_2X8 ? 0 : -EIO;
	} else if (st->mbus_fmt_code != MEDIA_BUS_FMT_UYVY8_2X8 ||
		   st->nosignal || st->timings.bt.width != (wide ? 2304 : 1920) ||
		   st->timings.bt.height != (wide ? 1440 : 1080) || st->timings.bt.interlaced ||
		   st->timings.bt.pixelclock < (wide ? 218000000 : 147500000) ||
		   st->timings.bt.pixelclock > (wide ? 220000000 : 149500000)) {
		ret = -ERANGE;
	} else {
		ret = active ? read_type(cl) : 0;
		if (!ret && active) {
			owned = sd;
			st->mbus_fmt_code = MEDIA_BUS_FMT_RGB888_1X24;
		}
	}
	mutex_unlock(&st->confctl_mutex);
	if (reset_bridge && !ret)
		msleep(320);
unlock:
	device_unlock(bridge);
	return ret;
}

static int __init lab_init(void)
{
	int ret;
	if (strcmp(utsname()->release, "6.12.69-rm10-slice1"))
		return -ENODEV;
	bridge = bus_find_device_by_name(&i2c_bus_type, NULL, "1-002b");
	if (!bridge)
		return -ENODEV;
	ret = set_mode(false);
	if (ret)
		put_device(bridge);
	return ret;
}
static void __exit lab_exit(void)
{
	if (owned && set_mode(true))
		pr_err("rm10_rgb: check mbus after unload\n");
	put_device(bridge);
}
module_init(lab_init);
module_exit(lab_exit);
MODULE_DESCRIPTION("RM10 1080p60 / 2304x1440p60 temporary LT6911C media bus format for validated RGB packets");
MODULE_LICENSE("GPL");
