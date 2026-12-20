/*
 * lt86102d: controller for the Lontium LT86102SXE HDMI 1:2 splitter of the GL.iNet RM10.
 *
 * The splitter takes the HDMI input from the computer and copies it to TX1 (the LT6911C capture
 * chip) and TX3 (the HDMI loop-out for a local monitor). This program initialises the chip, gives
 * the computer an EDID, tunes the receiver equaliser when the input clock changes, and switches the
 * outputs on and off. It replaces the vendor's closed lt86102sxe_setup; the register sequences were
 * taken from I2C traces of that program.
 *
 * EDID policy: the computer gets the capture chip's own EDID. 4K30 stays in it when no monitor is
 * on the loop-out or when the monitor accepts 4K30; otherwise the EDID is limited to 1080p, so the
 * monitor never receives a signal it cannot show. The EDID is rewritten only when it changes.
 *
 * HDR: when the monitor declares HDR, the computer also gets the monitor's HDR and colorimetry blocks
 * (not its deep colour: see add_hdr), and decides itself whether to send HDR; the device only passes the
 * signal.
 * When the capture chip loses the picture while the input still has one (it happens when the computer
 * switches HDR on or off), the EDID is written again: its hot-plug pulse makes the computer resend it.
 * The monitor's identity (maker, product, serial, name) and colours (gamma and the chromaticity of its
 * primaries and white) also go to the computer, so it sees that monitor and uses its colour profile.
 *
 * Interface kept from the vendor program, for the KVM services that use it:
 *   - SIGUSR1 closes and SIGUSR2 opens the loop-out, in privacy mode 3 (/etc/kvmd/user/privacy).
 *     With -w <socket>, mode 3 follows that Unix socket instead: the loop-out is closed while a process
 *     holds it (the KVM points it at the video streamer's socket; the streamer runs only while someone
 *     is watching). The socket file itself stays after the streamer exits, so /proc/net/unix decides.
 *   - /sys/bus/i2c/devices/3-0038/hdmi_out gets "connected" or "disconnected" for the loop-out,
 *     with an "add" or "remove" uevent on that path.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <linux/i2c.h>
#include <linux/i2c-dev.h>
#include <linux/netlink.h>
#include <linux/v4l2-subdev.h>
#include <linux/videodev2.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <syslog.h>
#include <time.h>
#include <unistd.h>

#define I2C_DEV       "/dev/i2c-3"
#define CHIP_ADDR     0x38
#define GPIO_IRQ      135          /* chip interrupt, falling edge */
#define GPIO_RESET    136          /* chip reset, active low */
#define SYSFS_NODE    "/sys/bus/i2c/devices/3-0038"
#define PRIVACY_FILE  "/etc/kvmd/user/privacy"   /* default; -p changes it */

#define PORT_CAPTURE  1            /* TX1: LT6911C */
#define PORT_MONITOR  3            /* TX3: HDMI loop-out */

#define CYCLE_MS      500          /* status poll period */

static int verbose;
static bool mac_fallback;          /* opt-in only, with -M and TX1 alone */
static unsigned bus_errors;       /* completed I2C retries which still failed */
static int aspect_mode;            /* -M prefers 2304x1440, -W prefers 1920x1200 */
static bool headless_1080;
static bool prefer_qhd;            /* -Q: make the headless timing preferred */
static bool offer_qhd;             /* -q: optional extra timing without a loop-out monitor */
static unsigned hpd_low_ms = 4000;  /* shorter pulses make macOS re-read the EDID but keep its mode */
static int i2c_fd = -1;
static volatile sig_atomic_t stop_requested;
static const char *privacy_file = PRIVACY_FILE;
static const char *watch_path;               /* -w: mode 3 closes the loop-out while a process holds it */
static volatile sig_atomic_t usr_event;      /* 1 = SIGUSR1, 2 = SIGUSR2 */
static volatile sig_atomic_t usr_count;

/* ---------------------------------------------------------------------------------------------- */
/* Logging and time */

static void logmsg(int prio, const char *fmt, ...)
{
	va_list ap;
	if (prio == LOG_DEBUG && !verbose)
		return;
	va_start(ap, fmt);
	if (isatty(STDERR_FILENO)) {
		vfprintf(stderr, fmt, ap);
		fputc('\n', stderr);
	} else {
		vsyslog(prio, fmt, ap);
	}
	va_end(ap);
}

static void msleep(unsigned ms)
{
	struct timespec t = { ms / 1000, (long)(ms % 1000) * 1000000L };
	while (nanosleep(&t, &t) && errno == EINTR && !stop_requested)
		;
}

static uint64_t now_ms(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (uint64_t)t.tv_sec * 1000 + (uint64_t)t.tv_nsec / 1000000;
}

/* ---------------------------------------------------------------------------------------------- */
/* Files and GPIO */

static int write_file(const char *path, const char *s)
{
	int fd = open(path, O_WRONLY | O_CLOEXEC);
	if (fd < 0)
		return -1;
	ssize_t n = write(fd, s, strlen(s));
	close(fd);
	return n == (ssize_t)strlen(s) ? 0 : -1;
}

static int read_file(const char *path, char *buf, size_t len)
{
	int fd = open(path, O_RDONLY | O_CLOEXEC);
	if (fd < 0)
		return -1;
	ssize_t n = read(fd, buf, len - 1);
	close(fd);
	if (n < 0)
		return -1;
	buf[n] = 0;
	return 0;
}

#ifdef RM10_GPIO_CDEV
/* 6.12 dynamically assigns GPIO bases. Request the two physical lines
 * on bank 4 by offset and fail closed if the chip label differs. */
#include <linux/gpio.h>
static int reset_fd = -1;

static int gpio_line(int offset, int output)
{
    int chip = open("/dev/gpiochip4", O_RDONLY | O_CLOEXEC);
    if (chip < 0) return -1;
    struct gpiochip_info info = {0};
    struct gpio_v2_line_request req = {.num_lines = 1};
    req.offsets[0] = offset;
    snprintf(req.consumer, sizeof(req.consumer), "lt86102d");
    if (output) {
        req.config.flags = GPIO_V2_LINE_FLAG_OUTPUT;
        req.config.num_attrs = 1;
        req.config.attrs[0].attr.id = GPIO_V2_LINE_ATTR_ID_OUTPUT_VALUES;
        req.config.attrs[0].attr.values = 1;
        req.config.attrs[0].mask = 1;
    } else {
        req.config.flags = GPIO_V2_LINE_FLAG_INPUT | GPIO_V2_LINE_FLAG_EDGE_FALLING;
    }
    int ok = !ioctl(chip, GPIO_GET_CHIPINFO_IOCTL, &info)
        && !strcmp(info.label, "gpio4") && info.lines == 32
        && !ioctl(chip, GPIO_V2_GET_LINE_IOCTL, &req);
    close(chip);
    return ok ? req.fd : -1;
}

static void gpio_set(int gpio, int v)
{
    struct gpio_v2_line_values values = {.bits = !!v, .mask = 1};
    if (gpio != GPIO_RESET || ioctl(reset_fd, GPIO_V2_LINE_SET_VALUES_IOCTL, &values)) {
        logmsg(LOG_ERR, "cannot set HDMI reset line");
        exit(1);
    }
}
#else
static void gpio_setup(int gpio, const char *dir, const char *edge)
{
	char path[64], num[8];
	snprintf(path, sizeof(path), "/sys/class/gpio/gpio%d", gpio);
	if (access(path, F_OK)) {
		snprintf(num, sizeof(num), "%d", gpio);
		write_file("/sys/class/gpio/export", num);
	}
	snprintf(path, sizeof(path), "/sys/class/gpio/gpio%d/direction", gpio);
	if (write_file(path, dir))
		logmsg(LOG_WARNING, "gpio%d: cannot set direction %s", gpio, dir);
	if (edge) {
		snprintf(path, sizeof(path), "/sys/class/gpio/gpio%d/edge", gpio);
		if (write_file(path, edge))
			logmsg(LOG_WARNING, "gpio%d: cannot set edge %s", gpio, edge);
	}
}

static void gpio_set(int gpio, int v)
{
	char path[64];
	snprintf(path, sizeof(path), "/sys/class/gpio/gpio%d/value", gpio);
	write_file(path, v ? "1" : "0");
}
#endif

/* ---------------------------------------------------------------------------------------------- */
/* I2C. Registers live in two banks (0x60 and 0x70) selected through register 0xff. */

static int i2c_xfer(struct i2c_msg *m, unsigned n)
{
	struct i2c_rdwr_ioctl_data d = { m, n };
	for (int tries = 0; tries < 3; tries++) {
		int done = ioctl(i2c_fd, I2C_RDWR, &d);
		if (done == (int)n)
			return 0;
		if (tries == 2) {
			int err = done < 0 ? errno : EIO;
			++bus_errors;
			if (bus_errors <= 3 || !(bus_errors & (bus_errors - 1)))
				logmsg(LOG_ERR, "I2C 0x%02x %s reg=0x%02x failures=%u error=%d (%s)",
				       CHIP_ADDR, n == 2 ? "read" : "write", m[0].buf[0],
				       bus_errors, err, strerror(err));
			break;
		}
		msleep(2);
	}
	return -1;
}

static int wr(uint8_t reg, uint8_t val)
{
	uint8_t b[2] = { reg, val };
	struct i2c_msg m = { CHIP_ADDR, 0, 2, b };
	return i2c_xfer(&m, 1);
}

/* Set when a read fails (rd then returns 0xff): a caller that would act on the value checks it. */
static bool rd_failed;

static uint8_t rd(uint8_t reg)
{
	uint8_t v = 0xff;
	struct i2c_msg m[2] = { { CHIP_ADDR, 0, 1, &reg }, { CHIP_ADDR, I2C_M_RD, 1, &v } };
	if (i2c_xfer(m, 2))
		rd_failed = true;
	return v;
}

static int wr_burst(uint8_t reg, const uint8_t *data, unsigned len)
{
	uint8_t b[1 + 128];
	if (len > 128)
		return -1;
	b[0] = reg;
	memcpy(b + 1, data, len);
	struct i2c_msg m = { CHIP_ADDR, 0, (uint16_t)(len + 1), b };
	return i2c_xfer(&m, 1);
}

static int rd_burst(uint8_t reg, uint8_t *data, unsigned len)
{
	struct i2c_msg m[2] = { { CHIP_ADDR, 0, 1, &reg }, { CHIP_ADDR, I2C_M_RD, (uint16_t)len, data } };
	return i2c_xfer(m, 2);
}

static void bank(uint8_t b) { wr(0xff, b); }

/* ---------------------------------------------------------------------------------------------- */
/* Chip blocks */

static void tx_all_off(void)
{
	bank(0x60);
	wr(0x97, 0x1b); wr(0xa7, 0x1b); wr(0xb7, 0x1b); wr(0xc7, 0x1b);
}

static void rx_hpd(bool high)
{
	bank(0x60);
	wr(0x47, high ? 0x70 : 0x30);
	logmsg(LOG_DEBUG, "RX HPD %s", high ? "high" : "low");
}

static void eq_table_init(void)
{
	static const uint8_t t[][2] = {
		{ 0x28, 0x11 },
		{ 0x29, 0x42 }, { 0x2b, 0x01 }, { 0x29, 0x7c }, { 0x2b, 0x02 }, { 0x29, 0xd4 }, { 0x2b, 0x03 },
		{ 0x29, 0x84 }, { 0x2b, 0x04 }, { 0x29, 0x18 }, { 0x2b, 0x05 }, { 0x29, 0x48 }, { 0x2b, 0x06 },
		{ 0x29, 0xb0 }, { 0x2b, 0x07 }, { 0x29, 0xd0 }, { 0x2b, 0x08 }, { 0x29, 0x90 }, { 0x2b, 0x09 },
		{ 0x29, 0xe0 }, { 0x2b, 0x0a }, { 0x29, 0x60 }, { 0x2b, 0x0b }, { 0x29, 0x20 }, { 0x2b, 0x0c },
		{ 0x28, 0xf1 },
		{ 0x29, 0xc0 }, { 0x2b, 0x0d }, { 0x29, 0x40 }, { 0x2b, 0x0e }, { 0x29, 0x80 }, { 0x2b, 0x0f },
		{ 0x28, 0xf1 }, { 0x29, 0x3e }, { 0x2b, 0x00 },
		{ 0x1e, 0x1f }, { 0x1f, 0x20 }, { 0x2a, 0x0b }, { 0x24, 0xd0 }, { 0x25, 0xb0 },
	};
	bank(0x70);
	for (size_t i = 0; i < sizeof(t) / sizeof(t[0]); i++)
		wr(t[i][0], t[i][1]);
}

/* Register setup after reset (vendor func_46bc). Leaves RX HPD low and all outputs off. */
static void chip_setup(void)
{
	static const uint8_t a[][2] = {
		{ 0x09, 0x00 }, { 0x09, 0xfc }, { 0x66, 0x02 },
		{ 0x0b, 0xdf }, { 0x8b, 0x20 }, { 0x8d, 0x11 }, { 0x84, 0xe8 }, { 0x88, 0xff }, { 0x48, 0x00 },
		{ 0x49, 0xff }, { 0x8f, 0x24 }, { 0x41, 0xf1 }, { 0x86, 0x61 }, { 0x87, 0x51 }, { 0x85, 0x92 },
		{ 0x8c, 0x88 }, { 0x10, 0xff }, { 0x44, 0x00 }, { 0x47, 0x30 },
	};
	bank(0x60);
	for (size_t i = 0; i < sizeof(a) / sizeof(a[0]); i++)
		wr(a[i][0], a[i][1]);
	bank(0x70);
	wr(0x2c, 0x05);
	tx_all_off();
	eq_table_init();
	bank(0x70);
	wr(0x23, 0x11); wr(0x2d, 0x06); wr(0x2e, 0x06); wr(0x2f, 0x06);
	bank(0x60);
	for (uint8_t r = 0x04; r <= 0x08; r++)
		wr(r, 0xff);
	for (uint8_t p = 0; p < 4; p++)
		wr(0x9d + 0x10 * p, 0x70);
	for (uint8_t p = 0; p < 4; p++)
		wr(0x9a + 0x10 * p, 0x02);
	/* HDCP: the vendor program first tries an external key that never loads on this board, resets
	 * and falls back to the internal key; go straight to the internal key. */
	bank(0x70);
	wr(0x95, 0xaa);
	wr(0x90, 0x39);
	wr(0x83, 0x02);
}

static unsigned chip_missing; /* resets in a row that found no chip */

static int chip_reset_and_setup(void)
{
	logmsg(LOG_DEBUG, "splitter reset asserted on GPIO4_B0");
	gpio_set(GPIO_RESET, 0);
	msleep(100);
	gpio_set(GPIO_RESET, 1);
	logmsg(LOG_DEBUG, "splitter reset released on GPIO4_B0");
	msleep(100);
	bank(0x60);
	uint8_t id0 = rd(0x00), id1 = rd(0x01);
	if (id0 != 0x61 || id1 != 0x04) {
		/* Said once: an absent chip would fill the log every few seconds. */
		logmsg(chip_missing ? LOG_DEBUG : LOG_ERR, "unexpected chip id %02x %02x", id0, id1);
		chip_missing++;
		return -1;
	}
	chip_setup();
	logmsg(LOG_INFO, chip_missing ? "chip ready, after %u tries" : "chip ready", chip_missing);
	chip_missing = 0;
	return 0;
}

/* ---------------------------------------------------------------------------------------------- */
/* Input clock: classification, equaliser tables, PLL and equaliser search */

enum res { RES_480, RES_720, RES_1080, RES_4K };
static const char *res_name[] = { "480p", "720p", "1080p", "4K" };

static bool clock_present(void)
{
	bank(0x70);
	rd_failed = false;
	uint8_t v = rd(0x44);
	return !rd_failed && (v & 0x08);
}

static enum res classify(void)
{
	bank(0x70);
	uint32_t v = ((uint32_t)(rd(0x44) & 0x07) << 16) | ((uint32_t)rd(0x45) << 8) | rd(0x46);
	logmsg(LOG_DEBUG, "clock counter %u", v);
	if (v > 0x2e63a) return RES_4K;
	if (v > 0x186a0) return RES_1080;
	if (v >= 0xc350) return RES_720;
	return RES_480;
}

static void eq_table(enum res r)
{
	static const uint8_t t[4][4] = {        /* 29 values for index 1..3, then 28 before index 0 */
		[RES_480]  = { 0xb0, 0xe0, 0x20, 0xf1 },
		[RES_720]  = { 0x48, 0xc0, 0x40, 0x31 },
		[RES_1080] = { 0x48, 0xc0, 0x40, 0xf1 },
		[RES_4K]   = { 0xb0, 0x20, 0x40, 0xf1 },
	};
	bank(0x70);
	wr(0x28, 0x11);
	for (int i = 0; i < 3; i++) {
		wr(0x29, t[r][i]);
		wr(0x2b, (uint8_t)(i + 1));
	}
	wr(0x28, t[r][3]);
	wr(0x29, 0x18);
	wr(0x2b, 0x00);
	wr(0x2a, 0x03);
	if (r == RES_480) {
		wr(0x2d, 0x01); wr(0x2e, 0x01); wr(0x2f, 0x01);
	}
}

static void pll_reset_and_release(void)
{
	bank(0x60);
	wr(0x10, 0xf0);
	wr(0x0b, 0x98);
	msleep(5);
	wr(0x0b, 0xd8);
	wr(0x10, 0xf8);
	int locked = 0;
	for (int i = 0; i < 6 && !locked; i++) {
		locked = rd(0x57) & 1;
		if (!locked)
			msleep(5);
	}
	logmsg(LOG_DEBUG, "RX PLL %s", locked ? "locked" : "not locked, continuing");
	wr(0x10, 0xff);
	wr(0x0b, 0xdf);
}

static bool wait_ready(uint8_t reg)
{
	for (int i = 0; i < 6; i++) {
		if ((rd(reg) & 7) == 7)
			return true;
		msleep(10);
	}
	return false;
}

static void eq_search(int bias)
{
	int best = 0, best_idx = 0;
	for (int idx = 0; idx < 4; idx++) {
		int score = 0;
		bank(0x70);
		wr(0x2d, (uint8_t)idx); wr(0x2e, (uint8_t)idx); wr(0x2f, (uint8_t)idx);
		wr(0x26, 0x08);
		bank(0x60);
		wr(0x0b, 0xd8);
		wr(0x0b, 0xdf);
		if (wait_ready(0x42)) {
			bank(0x70);
			wr(0x1f, 0x40);
			wr(0x26, 0x88);
			if (wait_ready(0x43)) {
				msleep(5);
				score = (rd(0x32) & 0x3f) + (rd(0x38) & 0x3f) + (rd(0x3e) & 0x3f);
			}
		}
		logmsg(LOG_DEBUG, "eq index %d score %d", idx, score);
		if (score > best + bias) {
			best = score;
			best_idx = idx;
		}
	}
	bank(0x70);
	wr(0x2d, (uint8_t)best_idx); wr(0x2e, (uint8_t)best_idx); wr(0x2f, (uint8_t)best_idx);
	wr(0x1f, 0x20);
	logmsg(LOG_INFO, "equaliser index %d", best_idx);
}

static void tune_input(void)
{
	msleep(80);
	enum res r = classify();
	logmsg(LOG_INFO, "input %s", res_name[r]);
	eq_table(r);
	pll_reset_and_release();
	if (r == RES_4K)
		msleep(10);
	if (r != RES_480)
		eq_search(r == RES_1080 ? 3 : r == RES_720 ? 5 : 0);
}

/* Interrupt pin: bit 5 of 0x1a is "input clock rose". Returns true when the input must be tuned. */
static bool handle_irq(void)
{
	bool tune = false;
	bank(0x60);
	rd_failed = false;
	uint8_t st = rd(0x1a);
	if (rd_failed)
		return false;
	if (st & 0x20) {
		wr(0x2a, 0xff);
		wr(0x2a, 0xdf);
		tx_all_off();
		bank(0x60);
		wr(0x0a, 0xf0);
		wr(0x0a, 0xff);
		logmsg(LOG_DEBUG, "input clock change");
		tune = true;
	}
	if (st & 0x80) {
		wr(0x2a, 0xdf);
		logmsg(LOG_DEBUG, "HDMI mode interrupt");
	}
	return tune;
}

/* ---------------------------------------------------------------------------------------------- */
/* EDID */

static const uint8_t dtd_1080p60[18] = {
	0x02, 0x3a, 0x80, 0x18, 0x71, 0x38, 0x2d, 0x40, 0x58, 0x2c, 0x45, 0x00, 0xc4, 0x8e, 0x21, 0x00, 0x00, 0x1e,
};

static void edid_checksum(uint8_t *blk)
{
	uint8_t s = 0;
	for (int i = 0; i < 127; i++)
		s += blk[i];
	blk[127] = (uint8_t)(0x100 - s);
}

static bool block_sum_ok(const uint8_t *blk)
{
	uint8_t s = 0;
	for (int i = 0; i < 128; i++)
		s += blk[i];
	return s == 0;
}

static bool edid_block0_ok(const uint8_t *e)
{
	static const uint8_t hdr[8] = { 0, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0 };
	return !memcmp(e, hdr, 8) && block_sum_ok(e);
}

static bool edid_has_cea(const uint8_t *e)
{
	return e[126] >= 1 && e[128] == 0x02 && e[129] >= 3 && block_sum_ok(e + 128);
}

/* Read one 128-byte block from the sink on a TX port through the chip's DDC master. */
static int ddc_read_block(int port, int blk, uint8_t *out)
{
	for (int seg = 0; seg < 4; seg++) {
		bool ok = false;
		int status = -1, response = -1;
		bank(0x70);
		wr(0xa6, (uint8_t)((blk * 4 + seg) * 32));
		for (int attempt = 0; attempt < 5 && !ok; attempt++) {
			uint8_t junk[32];
			if (attempt) {
				msleep(20);
				rd(0xf7);
				rd_burst(0xf0, junk, 32);
			}
			wr(0xa8, 0x01);
			wr(0xa8, 0x07);
			msleep(attempt ? 20 : 6);
			status = rd(0xe7);
			response = (status & 7) == 1 ? rd(0xf7) : -1;
			ok = response == 0xa0;
		}
		if (!ok || rd_burst(0xf0, out + seg * 32, 32)) {
			logmsg(LOG_DEBUG, "TX%d DDC block=%d segment=%d status=%d response=%d stage=%s",
			       port, blk, seg, status, response, ok ? "fifo" : "request");
			return -1;
		}
	}
	return 0;
}

static void ddc_reset(void)
{
	bank(0x60);
	wr(0x0d, 0xf0);
	wr(0x0d, 0xff);
}

/* Reads the EDID of the sink on a TX port. Returns the number of valid blocks (0, 1 or 2). */
static int read_sink_edid(int port, uint8_t e[256])
{
	int blocks = 0;
	unsigned before = bus_errors;
	const char *reason;
	memset(e, 0, 256);
	ddc_reset();
	bank(0x70);
	wr(0xa4, 0xa0);
	wr(0xa7, 0x20);
	wr(0xa3, (uint8_t)(0x70 + 2 * port));
	ddc_reset();
	if (ddc_read_block(port, 0, e))
		reason = "base-ddc";
	else if (!edid_block0_ok(e))
		reason = block_sum_ok(e) ? "base-header" : "base-checksum";
	else {
		blocks = 1;
		if (!e[126])
			reason = "no-extension";
		else if (ddc_read_block(port, 1, e + 128))
			reason = "extension-ddc";
		else if (!edid_has_cea(e))
			reason = block_sum_ok(e + 128) ? "extension-format" : "extension-checksum";
		else {
			blocks = 2;
			reason = "ok";
		}
	}
	bank(0x70);
	unsigned snapshot = bus_errors;
	uint8_t control = rd(0xa3);
	if (snapshot == bus_errors)
		wr(0xa3, control | 1);
	if (before != bus_errors) {
		reason = "splitter-i2c";
		blocks = 0;
	}
	logmsg(LOG_INFO, "TX%d EDID blocks=%d result=%s", port, blocks, reason);
	return blocks;
}

struct cea_block {
	uint8_t tag;               /* first byte without the length */
	uint8_t len;
	uint8_t data[31];
};

struct cea {
	uint8_t flags;             /* byte 3 */
	int nblocks;
	struct cea_block b[32];
	int ndtd;
	uint8_t dtd[6][18];
};

static void cea_parse(const uint8_t *blk, struct cea *c)
{
	memset(c, 0, sizeof(*c));
	c->flags = blk[3];
	int d = blk[2];
	if (d < 4 || d > 127)
		d = 4;
	for (int i = 4; i < d && c->nblocks < 32;) {
		uint8_t len = blk[i] & 0x1f;
		if (i + 1 + len > d)
			break;
		struct cea_block *b = &c->b[c->nblocks++];
		b->tag = blk[i] & 0xe0;
		b->len = len;
		memcpy(b->data, blk + i + 1, len);
		i += 1 + len;
	}
	if (blk[2] >= 4)
		for (int i = blk[2]; i + 18 <= 127 && c->ndtd < 6; i += 18)
			if (blk[i] || blk[i + 1])
				memcpy(c->dtd[c->ndtd++], blk + i, 18);
}

static int cea_build(const struct cea *c, uint8_t *blk)
{
	int i = 4;
	memset(blk, 0, 128);
	blk[0] = 0x02;
	blk[1] = 0x03;
	blk[3] = c->flags;
	for (int n = 0; n < c->nblocks; n++) {
		if (i + 1 + c->b[n].len > 127)
			return -1;
		blk[i++] = c->b[n].tag | c->b[n].len;
		memcpy(blk + i, c->b[n].data, c->b[n].len);
		i += c->b[n].len;
	}
	blk[2] = (uint8_t)i;
	for (int n = 0; n < c->ndtd && i + 18 <= 127; n++, i += 18)
		memcpy(blk + i, c->dtd[n], 18);
	edid_checksum(blk);
	return 0;
}

static bool is_hdmi_vsdb(const struct cea_block *b)
{
	return b->tag == 0x60 && b->len >= 5 && b->data[0] == 0x03 && b->data[1] == 0x0c && b->data[2] == 0x00;
}

static bool is_hf_vsdb(const struct cea_block *b)
{
	return b->tag == 0x60 && b->len >= 4 && b->data[0] == 0xd8 && b->data[1] == 0x5d && b->data[2] == 0xc4;
}

static int svd_vic(uint8_t svd)
{
	return (svd >= 129 && svd <= 192) ? (svd & 0x7f) : svd;
}

/* Video formats above 165 MHz (CTA-861): 1080p100/120 (63, 64, 77, 78), 1680x720p120 (85),
 * 2560x1080p50 and faster (89 to 92), and every 4K or larger format (93 on). */
static bool vic_above_165mhz(int vic)
{
	return vic == 63 || vic == 64 || vic == 77 || vic == 78 || vic == 85 || (vic >= 89 && vic <= 92) ||
	       vic >= 93;
}

static bool vic_is_4k30(int vic)
{
	return (vic >= 93 && vic <= 95) || (vic >= 98 && vic <= 100) || (vic >= 103 && vic <= 105);
}

static unsigned dtd_khz(const uint8_t *d) { return (unsigned)(d[0] | d[1] << 8) * 10; }
static unsigned dtd_hactive(const uint8_t *d) { return d[2] | (d[4] & 0xf0) << 4; }
static unsigned dtd_vactive(const uint8_t *d) { return d[5] | (d[7] & 0xf0) << 4; }

/* True when the sink advertises 3840x2160 at 30 Hz and a TMDS clock that carries it (297 MHz). */
static bool sink_takes_4k30(const uint8_t *e, int blocks)
{
	bool mode = false, clock = false;
	for (int i = 0x36; i <= 0x6c; i += 18)
		if ((e[i] || e[i + 1]) && dtd_hactive(e + i) >= 3840 && dtd_vactive(e + i) >= 2160 && dtd_khz(e + i) <= 300000)
			mode = true;
	if (blocks == 2) {
		struct cea c;
		cea_parse(e + 128, &c);
		for (int n = 0; n < c.nblocks; n++) {
			const struct cea_block *b = &c.b[n];
			if (b->tag == 0x40)
				for (int k = 0; k < b->len; k++)
					if (vic_is_4k30(svd_vic(b->data[k])))
						mode = true;
			if (is_hdmi_vsdb(b) && b->len >= 7 && b->data[6] >= 0x3c)
				clock = true;
			if (is_hf_vsdb(b))
				clock = true;
		}
		for (int n = 0; n < c.ndtd; n++)
			if (dtd_hactive(c.dtd[n]) >= 3840 && dtd_vactive(c.dtd[n]) >= 2160 && dtd_khz(c.dtd[n]) <= 300000)
				mode = true;
	}
	return mode && clock;
}

/* The extended-tag data block (tag 7) with this extended tag: 5 colorimetry, 6 HDR static metadata. */
static const struct cea_block *find_ext(const struct cea *c, uint8_t ext)
{
	for (int n = 0; n < c->nblocks; n++)
		if (c->b[n].tag == 0xe0 && c->b[n].len >= 1 && c->b[n].data[0] == ext)
			return &c->b[n];
	return NULL;
}

/* Bytes the CEA block takes, with every data block and detailed timing. */
static int cea_size(const struct cea *c)
{
	int i = 4;
	for (int n = 0; n < c->nblocks; n++)
		i += 1 + c->b[n].len;
	return i + 18 * c->ndtd;
}

/* Optional CVT-RB timing, 241.50 MHz, 2720 x 1481 total (+H, -V).
 * With -q, keep the original preferred mode. With -Q, move it to spare CTA space.
 * Never assume 4K30 support on a loop-out display implies QHD support. */
static void add_qhd_timing(struct cea *c, uint8_t *base)
{
	static const uint8_t qhd[18] = {
		0x56, 0x5e, 0x00, 0xa0, 0xa0, 0xa0, 0x29, 0x50, 0x30, 0x20, 0x35, 0x00,
		0x00, 0x00, 0x00, 0x00, 0x00, 0x1a,
	};
	/* CVT-RB 16:10 timings with +H/-V and 48/32/80 horizontal blanking.
	 * 218.75 MHz, 2464 x 1481 total. 154 MHz, 2080 x 1235 total. */
	static const uint8_t mac[18] = {
		0x73, 0x55, 0x00, 0xa0, 0x90, 0xa0, 0x29, 0x50, 0x30, 0x20, 0x36, 0x00,
		0x00, 0x00, 0x00, 0x00, 0x00, 0x1a,
	};
	static const uint8_t wuxga[18] = {
		0x28, 0x3c, 0x80, 0xa0, 0x70, 0xb0, 0x23, 0x40, 0x30, 0x20, 0x36, 0x00,
		0x00, 0x00, 0x00, 0x00, 0x00, 0x1a,
	};
	/* 3440x1440p40, 3600x1474 total, 212.26 MHz below 300 MHz. */
	static const uint8_t ultra[18] = {
		0xea, 0x52, 0x70, 0xa0, 0xd0, 0xa0, 0x22, 0x50, 0x30, 0x20, 0x3a, 0x00,
		0x00, 0x00, 0x00, 0x00, 0x00, 0x1a,
	};
	const uint8_t *timing = aspect_mode == 'U' ? ultra :
		aspect_mode == 'M' ? mac : aspect_mode == 'W' ? wuxga : qhd;
	if (c->ndtd >= 6 || cea_size(c) + 18 > 127)
		return;
	for (int i = 54; i <= 108; i += 18)
		if (!memcmp(base + i, timing, 12))
			return;
	for (int i = 0; i < c->ndtd; i++)
		if (!memcmp(c->dtd[i], timing, 12))
			return;
	uint8_t *d = c->dtd[c->ndtd++];
	memcpy(d, timing, 18);
	if (dtd_khz(base + 54)) {
		memcpy(d + 12, base + 54 + 12, 3);
		if (prefer_qhd) {
			/* Preserve the old first DTD and every fallback timing. */
			uint8_t original[18];
			memcpy(original, base + 54, 18);
			memcpy(base + 54, d, 18);
			memcpy(d, original, 18);
			base[24] |= 2;  /* EDID 1.3 preferred timing */
			edid_checksum(base);
		}
	}
}

/*
 * HDR from the monitor (block 1 of its EDID): its HDR static metadata and colorimetry blocks in the
 * capture chip's. False, with c unchanged, when the monitor has no HDR or the blocks would push out a
 * timing. The monitor's deep colour flags are not passed: 10 bits at 4:4:4 needs 1.25 times the pixel
 * clock (371 MHz for 4K30, 186 MHz for 1080p60), above the TMDS clock this EDID declares (300 and
 * 165 MHz), and a Mac sends it anyway, which the loop-out monitor shows as out of range. A Mac sends
 * HDR as YCbCr 4:2:2, which carries 10 or 12 bits at the 8-bit clock; other computers may send 8 bits.
 */
static bool add_hdr(struct cea *c, const uint8_t mon[256])
{
	struct cea m, t = *c;
	cea_parse(mon + 128, &m);
	const struct cea_block *hdr = find_ext(&m, 0x06), *colo = find_ext(&m, 0x05);
	if (!hdr || find_ext(c, 0x06))
		return false;
	/*
	 * The monitor's EDID is not trusted, so only the bytes CTA-861 defines reach the computer. Lengths count
	 * the extended tag byte. HDR static metadata is the tag, the EOTF byte, the metadata descriptors byte
	 * and up to 3 luminance bytes: 3 to 6. Colorimetry is the tag and 2 bytes: 3. A longer block is cut (a
	 * source ignores the bytes it does not know); a shorter one makes this a monitor without HDR.
	 */
	if (hdr->len < 3 || (colo && colo->len < 3))
		return false;
	struct cea_block h = *hdr, k;
	if (h.len > 6)
		h.len = 6;
	/*
	 * Only SDR and PQ (SMPTE ST 2084) reach the computer: the capture chip's driver takes BT.2020 as PQ and
	 * cannot tell HLG, so a source that sent HLG would be shown wrong. A monitor with no PQ is one without HDR.
	 */
	h.data[1] &= 0x05;
	if (!(h.data[1] & 0x04))
		return false;
	if (colo) {
		k = *colo;
		k.len = 3;
	}
	if (colo && !find_ext(&t, 0x05) && t.nblocks < 32)
		t.b[t.nblocks++] = k;
	if (t.nblocks >= 32)
		return false;
	t.b[t.nblocks++] = h;
	if (cea_size(&t) > 127)
		return false;
	*c = t;
	return true;
}

/*
 * Builds the EDID for the computer from the capture chip's EDID. allow_4k keeps 4K30 and declares
 * a 300 MHz TMDS clock; otherwise every format above 165 MHz is removed. mon, the loop-out monitor's
 * EDID (two blocks) or NULL, brings its HDR when it has one; *hdr says whether it did.
 */
static int build_rx_edid(const uint8_t cap[256], bool allow_4k, const uint8_t *mon, uint8_t out[256], bool *hdr)
{
	struct cea c;
	memcpy(out, cap, 256);
	cea_parse(cap + 128, &c);
	int vsdb = -1;
	for (int n = 0; n < c.nblocks; n++)
		if (is_hdmi_vsdb(&c.b[n]))
			vsdb = n;
	if (vsdb < 0)
		return -1;                       /* the capture chip always has one; refuse anything else */
	struct cea_block *v = &c.b[vsdb];
	/* No deep colour, whatever the capture chip's firmware declares: see add_hdr. */
	if (v->len >= 6)
		v->data[5] &= (uint8_t)~0x78;

	if (allow_4k) {
		while (v->len < 7)
			v->data[v->len++] = 0;
		if (v->data[6] < 0x3c)
			v->data[6] = 0x3c;
	} else {
		if (v->len >= 7 && v->data[6] > 0x21)
			v->data[6] = 0x21;
		for (int n = 0; n < c.nblocks; n++) {
			struct cea_block *b = &c.b[n];
			if (b->tag != 0x40)
				continue;
			int k = 0;
			for (int j = 0; j < b->len; j++)
				if (!vic_above_165mhz(svd_vic(b->data[j])))
					b->data[k++] = b->data[j];
			b->len = (uint8_t)k;
		}
		int k = 0;
		for (int n = 0; n < c.ndtd; n++)
			if (dtd_khz(c.dtd[n]) <= 165000)
				memcpy(c.dtd[k++], c.dtd[n], 18);
		c.ndtd = k;
		/* Block 0: the first detailed timing is the preferred mode; keep only timings up to 165 MHz. */
		uint8_t *d1 = out + 0x36;
		if (dtd_khz(d1) > 165000)
			memcpy(d1, dtd_1080p60, 18);
		for (int i = 0x48; i <= 0x6c; i += 18) {
			uint8_t *d = out + i;
			if ((d[0] || d[1]) && dtd_khz(d) > 165000) {
				memset(d, 0, 18);
				d[3] = 0x10;             /* dummy descriptor */
			} else if (!d[0] && !d[1] && d[3] == 0xfd && d[9] > 17) {
				d[9] = 17;               /* range limits: max pixel clock 170 MHz */
			}
		}
		edid_checksum(out);
	}
	bool with_hdr = mon && add_hdr(&c, mon);
	if (offer_qhd && allow_4k && !mon) {
		add_qhd_timing(&c, out);
		if (prefer_qhd)
			logmsg(LOG_INFO, "headless EDID prefers %ux%u", dtd_hactive(out + 54), dtd_vactive(out + 54));
	}
	if (hdr)
		*hdr = with_hdr;
	if (cea_build(&c, out + 128))
		return -1;
	return 0;
}

/*
 * The monitor name descriptor's 13 bytes as they should reach the computer. The text is printable ASCII and
 * ends at the first line feed or NUL (monitors pad with either, or with spaces); after it only line feeds,
 * NULs and spaces may follow. It needs one character that is not a space. out gets the text, a line feed
 * (when there is room) and spaces, as the standard has it. False for anything else: the caller keeps the
 * capture chip's own name.
 */
static bool clean_name(const uint8_t in[13], uint8_t out[13])
{
	int n = 0;
	bool text = false;
	while (n < 13 && in[n] != 0x0a && in[n] != 0x00) {
		if (in[n] < 0x20 || in[n] > 0x7e)
			return false;
		if (in[n] != 0x20)
			text = true;
		n++;
	}
	if (!text)
		return false;
	for (int i = n; i < 13; i++)
		if (in[i] != 0x0a && in[i] != 0x00 && in[i] != 0x20)
			return false;
	memset(out, ' ', 13);
	memcpy(out, in, (size_t)n);
	if (n < 13)
		out[n] = 0x0a;
	return true;
}

/*
 * The loop-out monitor's identity and colours into block 0: maker, product, serial, week and year
 * (bytes 8-17), gamma (0x17), the sRGB flag of the features byte (0x18), the chromaticity of red,
 * green, blue and white (0x19-0x22) and the monitor name descriptor. The timings stay the capture chip's.
 */
static void apply_monitor(uint8_t e[256], const uint8_t mon[256])
{
	memcpy(e + 8, mon + 8, 10);
	e[0x17] = mon[0x17];
	e[0x18] = (uint8_t)((e[0x18] & ~0x04) | (mon[0x18] & 0x04));
	memcpy(e + 0x19, mon + 0x19, 10);
	uint8_t *name = NULL;
	const uint8_t *mname = NULL;
	for (int i = 0x36; i <= 0x6c; i += 18) {
		if (!e[i] && !e[i + 1] && e[i + 3] == 0xfc)
			name = e + i;
		if (!mon[i] && !mon[i + 1] && mon[i + 3] == 0xfc)
			mname = mon + i;
	}
	uint8_t clean[13];
	if (name && mname && clean_name(mname + 5, clean))
		memcpy(name + 5, clean, 13);
	edid_checksum(e);
}

/* Writes the EDID the computer reads and pulses hot-plug so the computer picks it up. */
static bool write_rx_edid(const uint8_t e[256])
{
	unsigned before = bus_errors;
	bank(0x60);
	wr(0x66, 0x02);
	tx_all_off();
	rx_hpd(false);
	msleep(hpd_low_ms);
	bank(0x60);
	for (uint8_t r = 0x0a; r <= 0x11; r++)
		wr(r, 0xff);
	wr(0x66, 0x07);
	wr(0x65, 0x00);
	wr_burst(0x60, e, 128);
	wr(0x65, 0x80);
	wr_burst(0x60, e + 128, 128);
	for (uint8_t r = 0x04; r <= 0x08; r++)
		wr(r, 0xff);
	wr(0x22, 0xdf);
	wr(0x2a, 0xdf);
	wr(0x66, 0x04);
	if (before != bus_errors)
		return false;
	rx_hpd(true);
	bank(0x60);
	wr(0x88, 0x5d);
	if (before != bus_errors)
		return false;
	logmsg(LOG_INFO, "EDID written");
	return true;
}

/* ---------------------------------------------------------------------------------------------- */
/* Loop-out notifications, privacy */

static void notify_hdmi_out(bool connected)
{
	static const char *path = SYSFS_NODE "/hdmi_out";
	write_file(path, connected ? "connected" : "disconnected");
	int s = socket(AF_NETLINK, SOCK_DGRAM | SOCK_CLOEXEC, NETLINK_KOBJECT_UEVENT);
	if (s < 0)
		return;
	char msg[128];
	int n = snprintf(msg, sizeof(msg), "%s@%s", connected ? "add" : "remove", path);
	struct sockaddr_nl to = { .nl_family = AF_NETLINK, .nl_groups = 1 };
	sendto(s, msg, (size_t)n + 1, 0, (struct sockaddr *)&to, sizeof(to));
	close(s);
	logmsg(LOG_INFO, "HDMI out %s", connected ? "connected" : "disconnected");
}

/* Whether a process holds the Unix socket bound to path: its line in /proc/net/unix ends with the path. */
static bool socket_in_use(const char *path)
{
	FILE *f = fopen("/proc/net/unix", "re");
	if (!f)
		return false;
	char line[512];
	size_t n = strlen(path);
	bool found = false;
	while (!found && fgets(line, sizeof(line), f)) {
		size_t l = strcspn(line, "\n");
		found = l > n && line[l - n - 1] == ' ' && memcmp(line + l - n, path, n) == 0;
	}
	fclose(f);
	return found;
}

static int privacy_mode(void)
{
	char b[16];
	if (read_file(privacy_file, b, sizeof(b)))
		return 0;
	int m = atoi(b);
	return (m >= 0 && m <= 3) ? m : 0;
}

#ifdef RM10_MOONLIGHT
/* direct.rs creates the socket before publishing its matching lease. Ignore
 * abandoned socket files after a crash, just as we do for uStreamer. */
static bool moonlight_viewer(void)
{
    static const char dir[] = "/run/rm10-moonlight/state";
    char path[128];
    struct stat lease;
    snprintf(path, sizeof(path), "%s/hdmi.lease", dir);
    if (lstat(path, &lease) || !S_ISREG(lease.st_mode) ||
        (lease.st_size != 4 && lease.st_size != 16))
        return false;
    snprintf(path, sizeof(path), "%s/au-%llu.sock", dir, (unsigned long long)lease.st_ino);
    return socket_in_use(path);
}
#endif

/* Whether the loop-out may show the picture, following the vendor rules (see file header). */
static bool loopout_allowed(void)
{
	static bool open_ = true;
	static int prev_mode = -1, seen = 0;
	static bool was_open = true;
	int count = usr_count;               /* read once: a signal arriving later is seen next time */
	int mode = privacy_mode();
	if (mode == 2) {
		open_ = false;
	} else if (mode == 3) {
		if (watch_path) {
			open_ = !socket_in_use(watch_path);
#ifdef RM10_MOONLIGHT
            if (open_ && moonlight_viewer())
                open_ = false;
#endif
		} else {
			if (prev_mode == 1)
				open_ = false;
			if (count != seen)
				open_ = usr_event == 2;
		}
	} else {
		open_ = true;
	}
	if (mode != prev_mode)
		logmsg(LOG_INFO, "privacy mode %d", mode);
	if (open_ != was_open)
		logmsg(LOG_INFO, "loop-out %s", open_ ? "open" : "closed (privacy)");
	was_open = open_;
	prev_mode = mode;
	seen = count;
	return open_;
}

/* ---------------------------------------------------------------------------------------------- */
/* Main loop */

static void on_signal(int sig)
{
	if (sig == SIGUSR1 || sig == SIGUSR2) {
		usr_event = sig == SIGUSR1 ? 1 : 2;
		usr_count++;
	} else {
		stop_requested = 1;
	}
}

static int source_connected(void)
{
	char b[32];
	if (read_file(SYSFS_NODE "/hdmi_state", b, sizeof(b)))
		return -1;
	return !strncmp(b, "connected", 9);
}

/* TX hot-plug: bit 6 of 0x4a is TX1, bit 4 is TX3. A mask with bit n for port n, or -1 when the read
 * failed (its 0xff would say both outputs are connected). */
static int tx_mask(void)
{
	unsigned before = bus_errors;
	rd_failed = false;
	bank(0x60);
	uint8_t v = rd(0x4a);
	if (rd_failed || before != bus_errors)
		return -1;
	static int last = -1;
	if (last != (v & 0x50)) {
		last = v & 0x50;
		logmsg(LOG_INFO, "splitter HPD=0x%02x TX1=%d TX3=%d", v, !!(v & 0x40), !!(v & 0x10));
	}
	return (v & 0x40 ? 1 << PORT_CAPTURE : 0) | (v & 0x10 ? 1 << PORT_MONITOR : 0);
}

struct state {
	unsigned mask;             /* connected TX ports */
	bool have_rx_edid;
	bool fallback_active;
	unsigned capture_failures;
	bool edid_failing;         /* the last EDID from the capture chip could not be read or used */
	uint8_t rx_edid[256];
	bool tune_pending;
};

/* Source: test/edid-capture.hex. Use the exact same policy as a good TX1
 * read. Never borrow a monitor identity or fabricate a connected output. */
static const uint8_t known_capture[256] = {
	0x00, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x00, 0x32, 0x8d, 0x32, 0x31, 0x00, 0x88, 0x88, 0x88,
	0x20, 0x1e, 0x01, 0x03, 0x80, 0x0c, 0x07, 0x78, 0x0a, 0x0d, 0xc9, 0xa0, 0x57, 0x47, 0x98, 0x27,
	0x12, 0x48, 0x4c, 0x00, 0x00, 0x00, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01,
	0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x04, 0x74, 0x00, 0x30, 0xf2, 0x70, 0x5a, 0x80, 0xb0, 0x58,
	0x8a, 0x00, 0x00, 0x70, 0xf8, 0x00, 0x00, 0x1e, 0x02, 0x3a, 0x80, 0x18, 0x71, 0x38, 0x2d, 0x40,
	0x58, 0x2c, 0x45, 0x00, 0xc4, 0x8e, 0x21, 0x00, 0x00, 0x1e, 0x00, 0x00, 0x00, 0xfd, 0x00, 0x18,
	0x64, 0x14, 0x96, 0x1e, 0x00, 0x0a, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x00, 0x00, 0x00, 0xfc,
	0x00, 0x4c, 0x6f, 0x6e, 0x74, 0x69, 0x75, 0x6d, 0x20, 0x73, 0x65, 0x6d, 0x69, 0x0a, 0x01, 0x64,
	0x02, 0x03, 0x1d, 0xf0, 0x4a, 0x01, 0x04, 0x10, 0x1f, 0x20, 0x21, 0x22, 0x5d, 0x5e, 0x5f, 0x23,
	0x09, 0x04, 0x01, 0x83, 0x01, 0x00, 0x00, 0x65, 0x03, 0x0c, 0x00, 0x10, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xba,
};

static bool use_mac_fallback(struct state *s, int blocks, bool bus_ok)
{
	if (!mac_fallback || aspect_mode != 'M' || !offer_qhd || !prefer_qhd ||
	    s->mask != (1u << PORT_CAPTURE) || blocks == 2 || !bus_ok ||
	    (s->have_rx_edid && !s->fallback_active)) {
		s->capture_failures = 0;
		return false;
	}
	if (s->capture_failures < 3)
		s->capture_failures++;
	return s->capture_failures == 3;
}

/* Reads the sinks, decides the EDID, writes it when it changed (or when forced). */
static void refresh_edid(struct state *s, bool force)
{
	unsigned before = bus_errors;
	uint8_t cap[256], mon[256], rx[256];
	int cap_blocks = (s->mask & (1u << PORT_CAPTURE)) ? read_sink_edid(PORT_CAPTURE, cap) : 0;
	bool monitor = s->mask & (1u << PORT_MONITOR);
	int mon_blocks = monitor ? read_sink_edid(PORT_MONITOR, mon) : 0;

	if (!(s->mask & (1u << PORT_CAPTURE)))
		logmsg(LOG_DEBUG, "TX1 absent, skipping DDC");
	bool fallback = use_mac_fallback(s, cap_blocks, before == bus_errors);
	if (s->fallback_active && s->mask != (1u << PORT_CAPTURE)) {
		/* Never expose the headless profile on a newly attached loop-out. */
		rx_hpd(false);
		s->have_rx_edid = s->fallback_active = false;
	}
	if (before != bus_errors)
		return;
	if (fallback) {
		/* Recheck after the DDC wait, including any monitor hotplug. */
		if (tx_mask() != (1 << PORT_CAPTURE))
			return;
		memcpy(cap, known_capture, sizeof(cap));
		cap_blocks = 2;
	}

	/* DVI mode on ports whose sink has no CEA block. */
	bank(0x70);
	uint8_t aa = rd(0xaa);
	if (before != bus_errors)
		return;
	aa = (uint8_t)((cap_blocks == 2) ? (aa & ~(1u << PORT_CAPTURE)) : (aa | (1u << PORT_CAPTURE)));
	aa = (uint8_t)((!monitor || mon_blocks == 2) ? (aa & ~(1u << PORT_MONITOR)) : (aa | (1u << PORT_MONITOR)));
	if (wr(0xaa, aa))
		return;

	if (cap_blocks != 2) {
		if (s->have_rx_edid && !force)
			return;                      /* keep the last good EDID */
		if (!s->edid_failing)            /* once, not at every retry */
			logmsg(LOG_ERR, s->have_rx_edid ? "capture chip EDID unreadable, computer keeps the previous EDID"
			                                : "capture chip EDID unreadable, trying again");
		s->edid_failing = true;
		if (!s->have_rx_edid)
			return;
		memcpy(rx, s->rx_edid, 256);
	} else {
		bool allow_4k = !monitor ? !headless_1080 : (mon_blocks == 2 && sink_takes_4k30(mon, mon_blocks));
		bool hdr = false;
		if (build_rx_edid(cap, allow_4k, (monitor && mon_blocks == 2) ? mon : NULL, rx, &hdr)) {
			if (!s->edid_failing)
				logmsg(LOG_ERR, "cannot build EDID from the capture chip's EDID");
			s->edid_failing = true;
			return;
		}
		s->edid_failing = false;
		if (monitor)
			logmsg(LOG_INFO, "monitor %s 4K30, HDR %s", allow_4k ? "accepts" : "does not accept",
			       hdr ? "passed to the computer" : "not offered");
		if (monitor && mon_blocks >= 1)
			apply_monitor(rx, mon);
	}
	if (fallback && (!edid_block0_ok(rx) || !edid_has_cea(rx) ||
	    dtd_hactive(rx + 54) != 2304 || dtd_vactive(rx + 54) != 1440 ||
	    dtd_khz(rx + 54) != 218750))
		return;
	if (!force && s->have_rx_edid && !memcmp(rx, s->rx_edid, 256)) {
		s->fallback_active = fallback;
		logmsg(LOG_DEBUG, "EDID unchanged");
		return;
	}
	if (fallback)
		logmsg(LOG_WARNING, "TX1 DDC unavailable, using verified 2304x1440 fallback");
	if (!write_rx_edid(rx)) {
		logmsg(LOG_ERR, "EDID write failed, dropping cache");
		s->have_rx_edid = false;
		return;
	}
	s->fallback_active = fallback;
	memcpy(s->rx_edid, rx, 256);
	s->have_rx_edid = true;
}

/* Output enables (vendor func_59e0/func_3380): outputs on only while a real picture comes in.
 * Returns whether one does. */
static bool update_outputs(const struct state *s)
{
	bank(0x60);
	wr(0x0a, 0xbf);
	wr(0x0a, 0xff);
	msleep(100);
	rd_failed = false;
	unsigned htotal = (unsigned)rd(0x35) << 8 | rd(0x36);
	if (rd_failed)
		return false;
	bool allowed = loopout_allowed();
	if (htotal > 500) {
		wr(0x97, 0x5b);
		wr(0xa7, (s->mask & (1u << PORT_CAPTURE)) ? 0x3b : 0x1b);
		wr(0xb7, 0x1b);
		wr(0xc7, ((s->mask & (1u << PORT_MONITOR)) && allowed) ? 0x3b : 0x1b);
	} else {
		tx_all_off();
	}
	return htotal > 500;
}

/* The capture chip as a V4L2 subdevice: 1 when it has the picture, 0 when it has none, -1 unknown. */
static int capture_locked(void)
{
	static int fd = -2;                  /* -2: not looked for yet, -1: not found */
	if (fd == -2) {
		fd = -1;
		for (int i = 0; i < 32 && fd < 0; i++) {
			char p[64], name[64];
			snprintf(p, sizeof(p), "/sys/class/video4linux/v4l-subdev%d/name", i);
			if (read_file(p, name, sizeof(name)) || !strstr(name, "LT6911C"))
				continue;
			snprintf(p, sizeof(p), "/dev/v4l-subdev%d", i);
			fd = open(p, O_RDWR | O_CLOEXEC);
		}
		if (fd < 0)
			logmsg(LOG_INFO, "capture chip subdevice not found: no capture recovery");
	}
	if (fd < 0)
		return -1;
	struct v4l2_dv_timings t;
	if (!ioctl(fd, VIDIOC_SUBDEV_QUERY_DV_TIMINGS, &t))
		return 1;
	return errno == ENOLINK ? 0 : -1;
}

#define RECOVER_AFTER_MS 9000
#define RECOVER_TRIES    3

/*
 * Capture recovery: the input has a picture and the capture chip has had none for 9 s. The EDID is
 * written again, and its hot-plug pulse makes the computer resend the signal, as a replug would. Up
 * to 3 times, 30 s apart; then it waits until the capture chip has the picture again.
 *
 * 9 s because the capture driver needs up to about 7 s to take a mode it has to measure: it reads
 * nothing for 1.5 s after each interrupt of its chip, and measuring can make the chip interrupt once
 * more (seen at power-on: 6.7 s from the input's picture to the mode). At 6 s the recovery cut in just
 * before the mode was taken and cost another 10 s.
 */
static void recover_capture(struct state *s, bool picture)
{
	static uint64_t lost_since, wait_until;
	static int tries;
	if (!access("/run/rm10-rgb/owned", F_OK)) {
		lost_since = 0;
		tries = 0;
		return;
	}
	int locked = picture ? capture_locked() : -1;
	if (locked == 1)
		tries = 0;
	if (locked != 0) {
		lost_since = 0;
		return;
	}
	uint64_t t = now_ms();
	if (!lost_since)
		lost_since = t;
	if (tries >= RECOVER_TRIES || t - lost_since < RECOVER_AFTER_MS || t < wait_until)
		return;
	tries++;
	logmsg(LOG_INFO, "capture chip has no picture while the input has one: EDID again (%d of %d)",
	       tries, RECOVER_TRIES);
	refresh_edid(s, true);
	wait_until = now_ms() + 30000;
	lost_since = 0;
}

static int run(void)
{
#ifdef RM10_GPIO_CDEV
    int irq_fd = gpio_line(GPIO_IRQ % 32, 0);
    struct gpio_v2_line_event junk[16];
    if (irq_fd < 0) return -1;
    int fl = fcntl(irq_fd, F_GETFL, 0);
    if (fl >= 0)
        fcntl(irq_fd, F_SETFL, fl | O_NONBLOCK);
    const short gpio_poll = POLLIN;
#else
    const short gpio_poll = POLLPRI;
	char path[64];
	snprintf(path, sizeof(path), "/sys/class/gpio/gpio%d/value", GPIO_IRQ);
	int irq_fd = open(path, O_RDONLY | O_CLOEXEC);
	if (irq_fd < 0) {
		logmsg(LOG_ERR, "cannot open %s: %s", path, strerror(errno));
		return -1;
	}
	char junk[8];
	if (read(irq_fd, junk, sizeof(junk)) < 0)
		logmsg(LOG_DEBUG, "irq pin read: %s", strerror(errno));

#endif
	while (!stop_requested) {
		struct state s = { 0 };
		if (chip_reset_and_setup()) {
			/* 1 s, then longer while the chip stays absent, up to a minute. */
			msleep(chip_missing < 6 ? 1000u << (chip_missing - 1) : 60000);
			continue;
		}
		int first = tx_mask();
		if (first < 0) {
			msleep(1000);
			continue;
		}
		s.mask = (unsigned)first;
		notify_hdmi_out(s.mask & (1u << PORT_MONITOR));
		refresh_edid(&s, true);
		int src = source_connected();
		uint64_t next = 0;

		while (!stop_requested) {
			struct pollfd p = { irq_fd, gpio_poll, 0 };
			uint64_t now = now_ms();     /* read once: a second read could pass next and wrap */
			int left = next > now ? (int)(next - now) : 0;
			if (poll(&p, 1, s.tune_pending ? 20 : left) > 0) {
#ifdef RM10_GPIO_CDEV
				while (read(irq_fd, junk, sizeof(junk)) > 0)
					;
				if (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)
					logmsg(LOG_DEBUG, "irq pin read: %s", strerror(errno));
#else
				lseek(irq_fd, 0, SEEK_SET);
				if (read(irq_fd, junk, sizeof(junk)) < 0)
					logmsg(LOG_DEBUG, "irq pin read: %s", strerror(errno));
#endif
				if (handle_irq())
					s.tune_pending = true;
			}
			if (s.tune_pending && clock_present()) {
				s.tune_pending = false;
				tune_input();
				next = 0;
			}
			if (now_ms() < next)
				continue;
			next = now_ms() + CYCLE_MS;
			/* No EDID yet (the capture chip's could not be read at start): try again every cycle,
			 * since without one the computer sends nothing and nothing else would retry. */

			int now_src = source_connected();
			if (now_src != src) {
				logmsg(LOG_INFO, "computer %s", now_src == 1 ? "connected" : "disconnected");
				src = now_src;
				if (now_src != 1) {
					rx_hpd(false);
				} else {
					break;               /* reinitialise the chip, as after power-up */
				}
			}
			int read = tx_mask();
			unsigned m = read < 0 ? s.mask : (unsigned)read; /* a failed read changes nothing */
			if (read < 0)
				s.capture_failures = 0;
			if (read >= 0 && m == s.mask && !s.have_rx_edid && (m & (1u << PORT_CAPTURE)))
				refresh_edid(&s, false);
			if (m != s.mask) {
				s.capture_failures = 0;
				logmsg(LOG_INFO, "outputs connected: TX1 %s, TX3 %s",
				       m & (1u << PORT_CAPTURE) ? "yes" : "no", m & (1u << PORT_MONITOR) ? "yes" : "no");
				if ((m ^ s.mask) & (1u << PORT_MONITOR))
					notify_hdmi_out(m & (1u << PORT_MONITOR));
				s.mask = m;
				tx_all_off();
				if (m)
					refresh_edid(&s, false);
				else {
					s.have_rx_edid = s.fallback_active = false;
					rx_hpd(false);
				}
			}
			if (!s.tune_pending)
				recover_capture(&s, update_outputs(&s));
		}
	}
	close(irq_fd);
	return 0;
}

#ifndef LT86102D_TEST
int main(int argc, char **argv)
{
#ifdef RM10_LAB_MAC
	/* Trial initramfs only. Service arguments and the installed OS stay intact. */
	verbose = 1;
	mac_fallback = offer_qhd = prefer_qhd = true;
	aspect_mode = 'M';
#endif
	int opt;
	while ((opt = getopt(argc, argv, "vFHqQMWUl:p:w:")) != -1) {
		if (opt == 'v')
			verbose = 1;
		else if (opt == 'H')
			headless_1080 = true;
		else if (opt == 'F')
			mac_fallback = true;
		else if (opt == 'q' || opt == 'Q' || opt == 'M' || opt == 'W' || opt == 'U') {
			offer_qhd = true;
			prefer_qhd = opt != 'q';
			aspect_mode = opt;
		} else if (opt == 'l') {
			char *end = NULL;
			errno = 0;
			long v = strtol(optarg, &end, 10);
			if (errno || !optarg[0] || !end || *end || v < 0 || v > 60000) {
				fprintf(stderr, "invalid -l value: %s (expected 0..60000)\n", optarg);
				return 2;
			}
			hpd_low_ms = (unsigned)v;
		} else if (opt == 'p')
			privacy_file = optarg;
		else if (opt == 'w')
			watch_path = optarg;
		else {
			fprintf(stderr, "usage: %s [-v] [-q|-Q|-M [-F]|-W|-U|-H] [-l hpd_low_ms] [-p privacy_file] [-w watch_path]\n", argv[0]);
			return 2;
		}
	}
	if (headless_1080 && offer_qhd) return 2;
	if (mac_fallback && aspect_mode != 'M') {
		fprintf(stderr, "-F requires -M\n");
		return 2;
	}
	openlog("lt86102d", LOG_PID, LOG_DAEMON);

	struct sigaction sa = { 0 };
	sa.sa_handler = on_signal;
	sigemptyset(&sa.sa_mask);
	sigaction(SIGUSR1, &sa, NULL);
	sigaction(SIGUSR2, &sa, NULL);
	sigaction(SIGTERM, &sa, NULL);
	sigaction(SIGINT, &sa, NULL);

#ifdef RM10_GPIO_CDEV
    reset_fd = gpio_line(GPIO_RESET % 32, 1);
    if (reset_fd < 0) return 1;
#else
    gpio_setup(GPIO_RESET, "out", NULL);
	gpio_set(GPIO_RESET, 1);
	gpio_setup(GPIO_IRQ, "in", "falling");
#endif

	i2c_fd = open(I2C_DEV, O_RDWR | O_CLOEXEC);
	if (i2c_fd < 0) {
		logmsg(LOG_ERR, "cannot open %s: %s", I2C_DEV, strerror(errno));
		return 1;
	}
	logmsg(LOG_INFO, "started");
	int r = run();
	close(i2c_fd);
	logmsg(LOG_INFO, "stopped");
	return r ? 1 : 0;
}
#endif
