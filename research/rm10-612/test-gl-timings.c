// SPDX-License-Identifier: GPL-2.0
// Exercise the actual callback bodies against Linux UAPI and a stub state.
// No I2C bus, subdevice, or kernel registration is needed.
#include <assert.h>
#include <errno.h>
#include <linux/videodev2.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
typedef uint32_t u32;
struct v4l2_subdev { int unused; };
struct lt6911c {
	struct v4l2_subdev sd;
	int mutex, timing_ret;
	struct v4l2_dv_timings timings;
};
#define to_lt6911c(sd) ((struct lt6911c *)(sd))
static void mutex_lock(int *lock) { assert(!*lock); *lock = 1; }
static void mutex_unlock(int *lock) { assert(*lock); *lock = 0; }
#include "gl-timings.h"

int main(void)
{
	struct lt6911c lt = { .timing_ret = -ENOLINK };
	struct v4l2_dv_timings out = {0};
	struct v4l2_bt_timings bt = {
		.width = 2304, .height = 1440, .pixelclock = 218746000,
		.hfrontporch = 48, .hsync = 32, .hbackporch = 80,
		.vfrontporch = 3, .vsync = 6, .vbackporch = 32,
	};
	u32 status = ~0U;

	assert(!rm10_validate_bt(&bt, 2464, 1481));
	assert(rm10_validate_bt(&bt, 2463, 1481) == -ERANGE);
	assert(rm10_validate_bt(&bt, 2464, 0) == -ERANGE);
	assert(rm10_query_dv_timings(&lt.sd, 1, &out) == -EINVAL);
	assert(rm10_g_dv_timings(&lt.sd, 1, &out) == -EINVAL);
	assert(rm10_query_dv_timings(&lt.sd, 0, NULL) == -EINVAL);
	assert(rm10_g_input_status(&lt.sd, NULL) == -EINVAL);
	assert(rm10_g_dv_timings(&lt.sd, 0, &out) == -ENOLINK);
	assert(!rm10_g_input_status(&lt.sd, &status));
	assert(status == V4L2_IN_ST_NO_SIGNAL);
	lt.timings.bt = bt;
	lt.timing_ret = 0;
	assert(!rm10_query_dv_timings(&lt.sd, 0, &out));
	assert(out.bt.width == 2304 && out.bt.height == 1440);
	assert(out.bt.pixelclock == bt.pixelclock);
	assert(!rm10_g_input_status(&lt.sd, &status) && status == 0);
	lt.timing_ret = -ERANGE;
	assert(rm10_query_dv_timings(&lt.sd, 0, &out) == -ERANGE);
	assert(!rm10_g_input_status(&lt.sd, &status) && status == V4L2_IN_ST_NO_SYNC);
	lt.timing_ret = -EIO;
	assert(rm10_g_input_status(&lt.sd, &status) == -EIO);
	assert(rm10_query_dv_timings(&lt.sd, 0, &out) == -EIO);
	lt.timing_ret = -ENOLINK;
	out.bt.width = 0;
	assert(rm10_query_dv_timings(&lt.sd, 0, &out) == -ENOLINK);
	assert(out.bt.width == 0);
	assert(!rm10_g_dv_timings(&lt.sd, 0, &out));
	assert(out.bt.width == 2304 && !lt.mutex);
	bt.interlaced = 1;
	assert(rm10_validate_bt(&bt, 2464, 1481) == -ERANGE);
	bt.interlaced = 0;
	bt.pixelclock = 0;
	assert(rm10_validate_bt(&bt, 2464, 1481) == -ERANGE);
	puts("LT6911C callback checks OK");
}
