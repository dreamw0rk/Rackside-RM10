// SPDX-License-Identifier: GPL-2.0
// Injected only into the pinned GL.iNet LT6911C compile test.
// The resolution worker owns hardware sampling. Queries never reset the
// bridge, touch I2C, or change the active timing. No EDID or mode writes.
static int rm10_validate_bt(const struct v4l2_bt_timings *bt, u32 htotal, u32 vtotal)
{
	if (!bt->width || !bt->height || !bt->pixelclock ||
	    !bt->hsync || !bt->vsync ||
	    bt->interlaced != V4L2_DV_PROGRESSIVE ||
	    V4L2_DV_BT_FRAME_WIDTH(bt) != htotal ||
	    V4L2_DV_BT_FRAME_HEIGHT(bt) != vtotal)
		return -ERANGE;
	return 0;
}

static int rm10_query_dv_timings(struct v4l2_subdev *sd, unsigned int pad,
				 struct v4l2_dv_timings *timings)
{
	struct lt6911c *lt = to_lt6911c(sd);
	int ret;

	if (pad || !timings)
		return -EINVAL;
	mutex_lock(&lt->mutex);
	ret = lt->timing_ret;
	if (!ret)
		*timings = lt->timings;
	mutex_unlock(&lt->mutex);
	return ret;
}

static int rm10_g_dv_timings(struct v4l2_subdev *sd, unsigned int pad,
			     struct v4l2_dv_timings *timings)
{
	struct lt6911c *lt = to_lt6911c(sd);
	int ret = 0;

	if (pad || !timings)
		return -EINVAL;
	mutex_lock(&lt->mutex);
	/* The last valid active timing survives loss of the detected signal. */
	if (lt->timings.bt.width)
		*timings = lt->timings;
	else
		ret = lt->timing_ret ? lt->timing_ret : -ENOLINK;
	mutex_unlock(&lt->mutex);
	return ret;
}

static int rm10_g_input_status(struct v4l2_subdev *sd, u32 *status)
{
	struct lt6911c *lt = to_lt6911c(sd);
	int ret;

	if (!status)
		return -EINVAL;
	mutex_lock(&lt->mutex);
	ret = lt->timing_ret;
	mutex_unlock(&lt->mutex);
	if (!ret)
		*status = 0;
	else if (ret == -ENOLINK)
		*status = V4L2_IN_ST_NO_SIGNAL;
	else if (ret == -ERANGE)
		*status = V4L2_IN_ST_NO_SYNC;
	else
		return ret;
	return 0;
}
