#include "panel.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#include "logic.h"

#define TOUCH_NAME "SPD2010 touchscreen"
#define KEYS_NAME "keys"            /* gpio-keys: the reset button, KEY_RESTART */
#define BACKLIGHT "/sys/class/backlight/backlight"

/* ---- framebuffer ---- */

static uint8_t *fb;
static size_t fb_stride;
static uint8_t draw_buf[SCREEN_W * 60 * 4];

static void flush(lv_display_t *disp, const lv_area_t *area, uint8_t *px)
{
	int32_t x, y;
	const uint32_t *src = (const uint32_t *)px;

	for (y = area->y1; y <= area->y2; y++)
		for (x = area->x1; x <= area->x2; x++)
			*(uint32_t *)(fb + screen_to_fb(x, y, fb_stride)) = *src++;
	lv_display_flush_ready(disp);
}

lv_display_t *panel_display(const char *fb_path)
{
	struct fb_var_screeninfo var;
	struct fb_fix_screeninfo fix;
	lv_display_t *disp;
	int fd = open(fb_path, O_RDWR | O_CLOEXEC);

	if (fd < 0) {
		perror(fb_path);
		return NULL;
	}
	if (ioctl(fd, FBIOGET_VSCREENINFO, &var) || ioctl(fd, FBIOGET_FSCREENINFO, &fix)) {
		perror("framebuffer info");
		close(fd);
		return NULL;
	}
	if (var.xres != PANEL_W || var.yres != PANEL_H || var.bits_per_pixel != 32) {
		fprintf(stderr, "framebuffer is %ux%u %u bpp, expected %ux%u 32 bpp\n", var.xres, var.yres,
			var.bits_per_pixel, PANEL_W, PANEL_H);
		close(fd);
		return NULL;
	}
	fb_stride = fix.line_length;
	fb = mmap(NULL, fix.smem_len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	if (fb == MAP_FAILED) {
		perror("framebuffer map");
		close(fd);
		return NULL;
	}
	/* Turn the panel on if something blanked it (the touch controller is the same chip). */
	ioctl(fd, FBIOBLANK, FB_BLANK_UNBLANK);
	/* Keep fbcon cursor off /dev/fb0 if the kernel exposes it. */
	{
		FILE *cb = fopen("/sys/class/graphics/fbcon/cursor_blink", "w");

		if (cb) {
			fputs("0\n", cb);
			fclose(cb);
		}
	}

	disp = lv_display_create(SCREEN_W, SCREEN_H);
	lv_display_set_color_format(disp, LV_COLOR_FORMAT_XRGB8888);
	lv_display_set_buffers(disp, draw_buf, NULL, sizeof(draw_buf), LV_DISPLAY_RENDER_MODE_PARTIAL);
	lv_display_set_flush_cb(disp, flush);
	return disp;
}

/* ---- backlight ---- */

static bool write_sys(const char *path, int value)
{
	FILE *f = fopen(path, "w");
	bool ok;

	if (!f) {
		perror(path);
		return false;
	}
	ok = fprintf(f, "%d\n", value) > 0;
	if (fclose(f) != 0)
		ok = false;
	return ok;
}

bool panel_backlight(int percent)
{
	static int max;
	char buf[16] = "";
	FILE *f;
	bool ok;

	if (!max) {
		f = fopen(BACKLIGHT "/max_brightness", "r");
		if (f && fgets(buf, sizeof(buf), f))
			max = atoi(buf);
		if (f)
			fclose(f);
		if (max <= 0)
			max = 255;
	}
	if (percent <= 0)
		return write_sys(BACKLIGHT "/bl_power", FB_BLANK_POWERDOWN);
	ok = write_sys(BACKLIGHT "/brightness", (percent > 100 ? 100 : percent) * max / 100);
	ok = write_sys(BACKLIGHT "/bl_power", FB_BLANK_UNBLANK) && ok;
	return ok;
}

/* ---- touch ---- */

static struct {
	int fd;
	int max_x, max_y;
	int raw_x, raw_y;
	bool down;
	uint32_t last;	/* lv_tick of the last touch */
	uint32_t next_scan;
	bool asleep, woke, swallow;
} t = { .fd = -1 };

static int open_touch(void)
{
	DIR *dir = opendir("/dev/input");
	struct dirent *e;
	int fd = -1;

	if (!dir)
		return -1;
	while ((e = readdir(dir))) {
		char path[300], name[128] = "";
		struct input_absinfo ax, ay;

		if (strncmp(e->d_name, "event", 5))
			continue;
		snprintf(path, sizeof(path), "/dev/input/%s", e->d_name);
		fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
		if (fd < 0)
			continue;
		if (ioctl(fd, EVIOCGNAME(sizeof(name)), name) >= 0 && !strcmp(name, TOUCH_NAME) &&
		    !ioctl(fd, EVIOCGABS(ABS_X), &ax) && !ioctl(fd, EVIOCGABS(ABS_Y), &ay) && ax.maximum > 0 &&
		    ay.maximum > 0) {
			t.max_x = ax.maximum;
			t.max_y = ay.maximum;
			break;
		}
		close(fd);
		fd = -1;
	}
	closedir(dir);
	return fd;
}

static void read_touch(lv_indev_t *indev, lv_indev_data_t *data)
{
	struct input_event ev;
	int x, y;

	uint32_t now = lv_tick_get();

	if (t.fd < 0 && (int32_t)(now - t.next_scan) >= 0) {
		t.fd = open_touch();
		t.next_scan = now + 2000;
	}
	while (t.fd >= 0) {
		ssize_t n = read(t.fd, &ev, sizeof(ev));

		if (n < 0 && errno == EAGAIN)
			break;
		if (n != sizeof(ev)) {
			/* The device went away (driver restarted): look for it again. */
			close(t.fd);
			t.fd = -1;
			t.down = false;
			break;
		}
		if (ev.type == EV_ABS && ev.code == ABS_X)
			t.raw_x = ev.value;
		else if (ev.type == EV_ABS && ev.code == ABS_Y)
			t.raw_y = ev.value;
		else if (ev.type == EV_KEY && ev.code == BTN_TOUCH)
			t.down = ev.value != 0;
	}

	if (t.down) {
		t.last = lv_tick_get();
		if (t.asleep) {
			t.asleep = false;
			t.woke = true;
			t.swallow = true;
		}
	} else {
		t.swallow = false;
	}
	touch_to_screen(t.raw_x, t.raw_y, t.max_x ? t.max_x : PANEL_W, t.max_y ? t.max_y : PANEL_H, &x, &y);
	data->point.x = x;
	data->point.y = y;
	data->state = t.down && !t.swallow ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

lv_indev_t *panel_touch(void)
{
	lv_indev_t *indev = lv_indev_create();

	lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
	lv_indev_set_read_cb(indev, read_touch);
	t.last = lv_tick_get();
	return indev;
}

uint32_t panel_idle_ms(void)
{
	return lv_tick_elaps(t.last);
}

void panel_set_asleep(bool asleep)
{
	t.asleep = asleep;
}

bool panel_woke(void)
{
	bool woke = t.woke;

	t.woke = false;
	return woke;
}

/* ---- reset button ---- */

static struct {
	int fd;
	uint32_t next_scan, since;
} k = { .fd = -1 };

static int open_keys(void)
{
	DIR *dir = opendir("/dev/input");
	struct dirent *e;
	int fd = -1;

	if (!dir)
		return -1;
	while ((e = readdir(dir))) {
		char path[300], name[64] = "";

		if (strncmp(e->d_name, "event", 5))
			continue;
		snprintf(path, sizeof(path), "/dev/input/%s", e->d_name);
		fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
		if (fd < 0)
			continue;
		if (ioctl(fd, EVIOCGNAME(sizeof(name)), name) >= 0 && !strcmp(name, KEYS_NAME))
			break;
		close(fd);
		fd = -1;
	}
	closedir(dir);
	return fd;
}

uint32_t panel_reset_held_ms(void)
{
	unsigned char bits[KEY_MAX / 8 + 1];
	struct input_event ev;
	uint32_t now = lv_tick_get();
	bool down;

	if (k.fd < 0) {
		if ((int32_t)(now - k.next_scan) < 0)
			return 0;
		k.next_scan = now + 5000;
		k.fd = open_keys();
		if (k.fd < 0)
			return 0;
	}
	/* The state, not the events: the queue only needs emptying. */
	while (read(k.fd, &ev, sizeof(ev)) == sizeof(ev))
		;
	memset(bits, 0, sizeof(bits));
	if (ioctl(k.fd, EVIOCGKEY(sizeof(bits)), bits) < 0) {
		close(k.fd);
		k.fd = -1;
		k.since = 0;
		return 0;
	}
	down = bits[KEY_RESTART / 8] & (1 << (KEY_RESTART % 8));
	if (!down) {
		k.since = 0;
		return 0;
	}
	if (!k.since)
		k.since = now ? now : 1;
	return now - k.since + 1;
}
