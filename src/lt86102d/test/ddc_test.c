/* Emulate the splitter, never open real GPIO, I2C or video devices. */
#define LT86102D_TEST
#define ioctl test_ioctl
#define nanosleep test_nanosleep
#include "../lt86102d.c"
#undef ioctl
#undef nanosleep
#include <assert.h>

static uint8_t sink[256], published[256], selected, offset, pos, hpd;
static int ddc_stuck, fault, writes, fail_write, reads;

int test_nanosleep(const struct timespec *t, struct timespec *rem)
{
	(void)t;
	(void)rem;
	return 0;
}

int test_ioctl(int fd, unsigned long request, ...)
{
	assert(fd == -1 && request == I2C_RDWR);
	va_list args;
	va_start(args, request);
	struct i2c_rdwr_ioctl_data *io = va_arg(args, struct i2c_rdwr_ioctl_data *);
	va_end(args);
	struct i2c_msg *m = io->msgs;
	uint8_t reg = m[0].buf[0];
	assert(m[0].addr == 0x38);
	if (fault || (fail_write && m[0].len == 129)) {
		errno = ETIMEDOUT;
		return -1;
	}
	if (io->nmsgs == 2) {
		uint8_t *out = m[1].buf;
		assert(m[1].flags == I2C_M_RD);
		if (reg == 0xf0) {
			assert(selected == 0x70 && m[1].len == 32 && offset <= 224);
			memcpy(out, sink + offset, 32);
			reads++;
		} else {
			assert(m[1].len == 1);
			*out = reg == 0x4a ? hpd : reg == 0xe7 ? !ddc_stuck : reg == 0xf7 ? 0xa0 : 0;
		}
		return 2;
	}
	assert(io->nmsgs == 1);
	uint8_t val = m[0].buf[1];
	if (reg == 0xff) selected = val;
	if (selected == 0x70 && reg == 0xa6) offset = val;
	if (selected == 0x60 && reg == 0x65) pos = val;
	if (selected == 0x60 && reg == 0x60 && m[0].len == 129) {
		assert(pos == 0 || pos == 128);
		memcpy(published + pos, m[0].buf + 1, 128);
		writes++;
	}
	return 1;
}

int main(void)
{
	uint8_t ref[256];
	memcpy(sink, known_capture, 256);
	aspect_mode = 'M';
	prefer_qhd = offer_qhd = true;
	assert(!build_rx_edid(known_capture, true, NULL, ref, NULL));
	assert(edid_block0_ok(ref) && edid_has_cea(ref));
	assert(dtd_hactive(ref + 54) == 2304 && dtd_vactive(ref + 54) == 1440);
	assert(dtd_khz(ref + 54) == 218750);
	struct state s = {0};
	mac_fallback = true;
	for (int i = 0; i < 4; ++i) refresh_edid(&s, false);
	assert(!reads && !writes && !s.have_rx_edid);
	hpd = 0x40;
	s.mask = tx_mask();
	fault = 1;
	assert(tx_mask() < 0);
	for (int i = 0; i < 4; ++i) refresh_edid(&s, false);
	assert(!s.have_rx_edid && !s.capture_failures && !writes);
	fault = 0;
	ddc_stuck = 1;
	mac_fallback = false;
	for (int i = 0; i < 4; ++i) refresh_edid(&s, false);
	assert(!writes && !s.have_rx_edid);
	mac_fallback = true;
	refresh_edid(&s, false);
	refresh_edid(&s, false);
	assert(!writes);
	hpd = 0x50; /* TX3 appears during the final headless read. */
	refresh_edid(&s, false);
	assert(!writes);
	s.mask = tx_mask();
	for (int i = 0; i < 4; ++i) refresh_edid(&s, false);
	assert(!writes);
	hpd = 0x40;
	s.mask = tx_mask();
	ddc_stuck = 0;
	sink[255] ^= 1;
	for (int i = 0; i < 3; ++i) refresh_edid(&s, false);
	assert(writes == 2 && s.have_rx_edid && s.fallback_active);
	assert(!memcmp(published, ref, sizeof(ref)));
	hpd = 0x50;
	s.mask = tx_mask();
	refresh_edid(&s, false);
	assert(!s.have_rx_edid && !s.fallback_active);
	hpd = 0x40;
	s.mask = tx_mask();
	sink[255] ^= 1;
	fail_write = 1;
	refresh_edid(&s, false);
	assert(!s.have_rx_edid && !s.fallback_active);
	fail_write = 0;
	refresh_edid(&s, false);
	assert(writes == 4 && s.have_rx_edid && !s.fallback_active);
	assert(!memcmp(published, ref, sizeof(ref)));
	ddc_stuck = 1;
	for (int i = 0; i < 4; ++i) refresh_edid(&s, false);
	assert(writes == 4 && s.have_rx_edid && !s.fallback_active);
	puts("PASS HPD, transport errors, incomplete DDC, fallback, monitor and HPD recovery");
}
