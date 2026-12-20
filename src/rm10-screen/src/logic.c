#include "logic.h"

#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

void touch_to_screen(int tx, int ty, int max_x, int max_y, int *x, int *y)
{
	if (tx < 0)
		tx = 0;
	if (ty < 0)
		ty = 0;
	if (tx > max_x)
		tx = max_x;
	if (ty > max_y)
		ty = max_y;
	/* The panel's long side runs bottom to top on the screen; its short side runs top to bottom. */
	*x = (SCREEN_W - 1) - ty * (SCREEN_W - 1) / max_y;
	*y = tx * (SCREEN_H - 1) / max_x;
}

size_t screen_to_fb(int x, int y, size_t stride)
{
	int fx = y;
	int fy = (PANEL_H - 1) - x;

	return (size_t)fy * stride + (size_t)fx * 4;
}

static const char *const days[LANG_COUNT][7] = {
	{ "SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT" },
	{ "DOM", "SEG", "TER", "QUA", "QUI", "SEX", "SÁB" },
};
static const char *const months[LANG_COUNT][12] = {
	{ "JAN", "FEB", "MAR", "APR", "MAY", "JUN", "JUL", "AUG", "SEP", "OCT", "NOV", "DEC" },
	{ "JAN", "FEV", "MAR", "ABR", "MAI", "JUN", "JUL", "AGO", "SET", "OUT", "NOV", "DEZ" },
};

void format_date(char *buf, size_t len, const struct tm *tm, enum lang lang)
{
	snprintf(buf, len, "%s %02d %s", days[lang][tm->tm_wday % 7], tm->tm_mday, months[lang][tm->tm_mon % 12]);
}

void format_time(char *buf, size_t len, const struct tm *tm)
{
	snprintf(buf, len, "%02d:%02d", tm->tm_hour, tm->tm_min);
}

void format_uptime(char *buf, size_t len, long seconds, enum lang lang)
{
	long days_up = seconds / 86400, hours = seconds % 86400 / 3600, minutes = seconds % 3600 / 60;
	static const char *const day[LANG_COUNT][2] = { { "day", "days" }, { "dia", "dias" } };

	if (days_up > 0)
		snprintf(buf, len, "%ld %s %ld h", days_up, day[lang][days_up != 1], hours);
	else if (hours > 0)
		snprintf(buf, len, "%ld h %ld min", hours, minutes);
	else
		snprintf(buf, len, "%ld min", minutes);
}

void format_uptime_short(char *buf, size_t len, long seconds)
{
	long days_up = seconds / 86400, hours = seconds % 86400 / 3600, minutes = seconds % 3600 / 60;

	if (days_up > 0)
		snprintf(buf, len, "%ld d %ld h", days_up, hours);
	else if (hours > 0)
		snprintf(buf, len, "%ld h %ld min", hours, minutes);
	else
		snprintf(buf, len, "%ld min", minutes);
}

static size_t qr_escaped(char *buf, size_t len, size_t at, const char *s)
{
	for (; *s && at + 2 < len; s++) {
		if (strchr("\\;,:\"", *s))
			buf[at++] = '\\';
		buf[at++] = *s;
	}
	buf[at] = '\0';
	return at;
}

void wifi_qr_text(char *buf, size_t len, const char *ssid, const char *password)
{
	size_t at;

	if (len < 16) {
		if (len)
			buf[0] = '\0';
		return;
	}
	at = (size_t)snprintf(buf, len, "WIFI:T:WPA;S:");
	at = qr_escaped(buf, len, at, ssid);
	if (at + 4 >= len)
		return;
	at += (size_t)snprintf(buf + at, len - at, ";P:");
	at = qr_escaped(buf, len, at, password);
	if (at + 3 >= len)
		return;
	snprintf(buf + at, len - at, ";;");
}

void upper_copy(char *dst, size_t len, const char *src)
{
	size_t i;

	if (!len)
		return;
	for (i = 0; i + 1 < len && src[i]; i++)
		dst[i] = (char)toupper((unsigned char)src[i]);
	dst[i] = '\0';
}

void format_hdmi(char *buf, size_t len, const struct state *st, enum lang lang)
{
	if (st->hdmi_signal && st->hdmi_width > 0 && st->hdmi_height > 0)
		snprintf(buf, len, "HDMI %d×%d", st->hdmi_width, st->hdmi_height);
	else
		snprintf(buf, len, "%s", lang == LANG_PT ? "SEM SINAL" : "NO SIGNAL");
}

void format_link(char *buf, size_t len, int mbps)
{
	if (mbps <= 0)
		snprintf(buf, len, "%s", "");
	else if (mbps < 1000)
		snprintf(buf, len, "%d Mb/s", mbps);
	else if (mbps % 1000)
		snprintf(buf, len, "%d.%d Gb/s", mbps / 1000, mbps % 1000 / 100);
	else
		snprintf(buf, len, "%d Gb/s", mbps / 1000);
}

int signal_bars(int dbm)
{
	if (dbm >= 0)
		return 0;
	if (dbm >= -55)
		return 4;
	if (dbm >= -65)
		return 3;
	if (dbm >= -75)
		return 2;
	return 1;
}

/* SHA-256 (FIPS 180-4), small and plain: it hashes a few bytes of PIN. */
static const uint32_t sha_k[64] = {
	0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
	0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
	0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
	0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
	0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
	0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
	0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
	0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
};

#define ROR(x, n) ((x) >> (n) | (x) << (32 - (n)))

static void sha_block(uint32_t h[8], const uint8_t *p)
{
	uint32_t w[64], a, b, c, d, e, f, g, k, t1, t2;
	int i;

	for (i = 0; i < 16; i++)
		w[i] = (uint32_t)p[4 * i] << 24 | (uint32_t)p[4 * i + 1] << 16 | (uint32_t)p[4 * i + 2] << 8 | p[4 * i + 3];
	for (i = 16; i < 64; i++)
		w[i] = w[i - 16] + (ROR(w[i - 15], 7) ^ ROR(w[i - 15], 18) ^ w[i - 15] >> 3) + w[i - 7] +
		       (ROR(w[i - 2], 17) ^ ROR(w[i - 2], 19) ^ w[i - 2] >> 10);
	a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], k = h[7];
	for (i = 0; i < 64; i++) {
		t1 = k + (ROR(e, 6) ^ ROR(e, 11) ^ ROR(e, 25)) + ((e & f) ^ (~e & g)) + sha_k[i] + w[i];
		t2 = (ROR(a, 2) ^ ROR(a, 13) ^ ROR(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
		k = g, g = f, f = e, e = d + t1, d = c, c = b, b = a, a = t1 + t2;
	}
	h[0] += a, h[1] += b, h[2] += c, h[3] += d, h[4] += e, h[5] += f, h[6] += g, h[7] += k;
}

void sha256_hex(const void *data, size_t len, char out[65])
{
	uint32_t h[8] = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 };
	const uint8_t *p = data;
	uint8_t last[128] = { 0 };
	size_t rest = len % 64, tail, i;
	uint64_t bits = (uint64_t)len * 8;

	for (i = 0; i + 64 <= len; i += 64)
		sha_block(h, p + i);
	memcpy(last, p + len - rest, rest);
	last[rest] = 0x80;
	tail = rest < 56 ? 64 : 128;
	for (i = 0; i < 8; i++)
		last[tail - 1 - i] = (uint8_t)(bits >> (8 * i));
	sha_block(h, last);
	if (tail == 128)
		sha_block(h, last + 64);
	for (i = 0; i < 8; i++)
		snprintf(out + 8 * i, 9, "%08x", h[i]);
}

bool pin_valid(const char *pin)
{
	int i;

	for (i = 0; i < PIN_LEN; i++)
		if (pin[i] < '0' || pin[i] > '9')
			return false;
	return pin[PIN_LEN] == '\0';
}

void pin_hash(const char *salt, const char *pin, char out[65])
{
	char buf[96];
	int n = snprintf(buf, sizeof(buf), "%s:%s", salt, pin);

	sha256_hex(buf, (size_t)n, out);
	memset(buf, 0, sizeof(buf));
}

int signal_percent(int dbm)
{
	if (dbm >= 0)
		return 0;
	if (dbm <= -100)
		return 0;
	if (dbm >= -50)
		return 100;
	return 2 * (dbm + 100);
}

int signal_bars_percent(int percent)
{
	if (percent > 75)
		return 4;
	if (percent > 50)
		return 3;
	if (percent > 25)
		return 2;
	return 1;
}

bool wifi_password_ok(enum wifi_sec sec, const char *password)
{
	size_t n = strlen(password), i;

	if (sec == SEC_OPEN)
		return n == 0;
	if (sec == SEC_OTHER || n < 8 || n > 63)
		return false;
	for (i = 0; i < n; i++)
		if ((unsigned char)password[i] < 0x20 || (unsigned char)password[i] > 0x7e)
			return false;
	return true;
}

void tail_copy(char *dst, size_t len, const char *text, int max)
{
	const char *p = text + strlen(text);
	int chars = 0;

	/* Walk back over UTF-8 characters until max - 1 fit. */
	while (p > text) {
		const char *q = p - 1;

		while (q > text && ((unsigned char)*q & 0xC0) == 0x80)
			q--;
		if (chars + 1 > max - 1 && q > text)
			break;
		p = q;
		chars++;
	}
	if (p == text)
		snprintf(dst, len, "%s", text);
	else
		snprintf(dst, len, "…%s", p);
}

int refresh_hz(unsigned long long pixelclock, int total_w, int total_h)
{
	unsigned long long frame = (unsigned long long)total_w * (unsigned long long)total_h;

	if (!pixelclock || total_w <= 0 || total_h <= 0)
		return 0;
	return (int)((pixelclock + frame / 2) / frame);
}

bool hdmi_out_open(int mode, bool watched)
{
	return mode == 0 || (mode == 3 && !watched);
}

int jpeg_scale_denom(int w, int h, int min_w, int min_h)
{
	int d;

	for (d = 8; d > 1; d /= 2)
		if (w / d >= min_w && h / d >= min_h)
			return d;
	return 1;
}

void fit_inside(int src_w, int src_h, int dst_w, int dst_h, int *x, int *y, int *w, int *h)
{
	if (src_w <= 0 || src_h <= 0) {
		*x = *y = 0;
		*w = dst_w;
		*h = dst_h;
		return;
	}
	if ((long long)src_w * dst_h >= (long long)src_h * dst_w) {
		*w = dst_w;
		*h = (int)((long long)src_h * dst_w / src_w);
	} else {
		*h = dst_h;
		*w = (int)((long long)src_w * dst_h / src_h);
	}
	*x = (dst_w - *w) / 2;
	*y = (dst_h - *h) / 2;
}

#define WS_MAX_PAYLOAD (1u << 20)

size_t ws_frame_parse(const unsigned char *buf, size_t len, int *opcode, size_t *payload_off, size_t *payload_len)
{
	size_t off = 2, n;
	int i;

	if (len < 2)
		return 0;
	if (buf[1] & 0x80)          /* a server never masks */
		return WS_BAD;
	n = buf[1] & 0x7f;
	if (n == 126) {
		if (len < 4)
			return 0;
		n = (size_t)buf[2] << 8 | buf[3];
		off = 4;
	} else if (n == 127) {
		if (len < 10)
			return 0;
		for (n = 0, i = 2; i < 10; i++) {
			if (n > WS_MAX_PAYLOAD)
				return WS_BAD;
			n = n << 8 | buf[i];
		}
		off = 10;
	}
	if (n > WS_MAX_PAYLOAD)
		return WS_BAD;
	if (len < off + n)
		return 0;
	*opcode = buf[0] & 0x0f;
	*payload_off = off;
	*payload_len = n;
	return off + n;
}

size_t ws_frame_make(unsigned char *out, int opcode, const unsigned char *payload, size_t len, const unsigned char mask[4])
{
	size_t i;

	if (len > 125)
		len = 125;
	out[0] = (unsigned char)(0x80 | (opcode & 0x0f));
	out[1] = (unsigned char)(0x80 | len);
	memcpy(out + 2, mask, 4);
	for (i = 0; i < len; i++)
		out[6 + i] = payload[i] ^ mask[i % 4];
	return 6 + len;
}

bool credit_parse(char *line, struct credit *out)
{
	char *field[4], *p = line;
	int i;

	line[strcspn(line, "\r\n")] = '\0';
	for (i = 0; i < 4; i++) {
		field[i] = p;
		p = strchr(p, '\t');
		if (i < 3) {
			if (!p)
				return false;
			*p++ = '\0';
		}
	}
	if (!field[1][0])
		return false;
	out->main = field[0][0] == '1';
	out->name = field[1];
	out->version = field[2];
	out->license = field[3];
	return true;
}

static const char *const lang_codes[LANG_COUNT] = { "en", "pt" };

const char *lang_code(enum lang lang)
{
	return lang_codes[lang];
}

bool lang_parse(const char *code, enum lang *lang)
{
	int i;

	for (i = 0; i < LANG_COUNT; i++)
		if (!strcmp(code, lang_codes[i])) {
			*lang = (enum lang)i;
			return true;
		}
	return false;
}

bool clock_is_set(time_t now)
{
	return now >= 1735689600; /* 2025-01-01 */
}

void format_utc_offset(char *buf, size_t len, int minutes)
{
	int a = minutes < 0 ? -minutes : minutes;

	if (!minutes)
		snprintf(buf, len, "UTC");
	else if (a % 60)
		snprintf(buf, len, "UTC%s%d:%02d", minutes < 0 ? "\u2212" : "+", a / 60, a % 60);
	else
		snprintf(buf, len, "UTC%s%d", minutes < 0 ? "\u2212" : "+", a / 60);
}

void format_zone(char *buf, size_t len, const char *zone, int skip)
{
	size_t n = 0;

	if (!len)
		return;
	for (; skip > 0 && strchr(zone, '/'); skip--)
		zone = strchr(zone, '/') + 1;
	for (; *zone && n + 1 < len; zone++)
		buf[n++] = *zone == '_' ? ' ' : *zone;
	buf[n] = '\0';
}

bool blank_sample(struct blank *b, int mean, int peak)
{
	if (mean < BLANK_MEAN_MAX && peak < BLANK_PEAK_MAX) {
		if (++b->run >= BLANK_SAMPLES)
			b->blank = true;
	} else {
		b->run = 0;
		b->blank = false;
	}
	return b->blank;
}

void picture_luma(const uint32_t *px, int w, int h, int step, int *mean, int *peak)
{
	long sum = 0, n = 0;
	int x, y, top = 0;

	for (y = step / 2; y < h; y += step)
		for (x = step / 2; x < w; x += step) {
			uint32_t c = px[y * w + x];
			int l = (int)((77 * (c >> 16 & 0xff) + 150 * (c >> 8 & 0xff) + 29 * (c & 0xff)) >> 8);

			sum += l;
			n++;
			if (l > top)
				top = l;
		}
	*mean = n ? (int)(sum / n) : 0;
	*peak = top;
}

/* The job first (it is what is happening), then the last check. */
enum update_status update_status(const struct update_view *u)
{
	if (!u->known)
		return UPS_UNKNOWN;
	if (!strcmp(u->job, "installing") || !strcmp(u->job, "restarting"))
		return UPS_RESTARTING;
	if (!strcmp(u->job, "downloading"))
		return UPS_DOWNLOADING;
	if (!strcmp(u->job, "verifying") || !strcmp(u->job, "approving"))
		return UPS_VERIFYING;
	if (!strcmp(u->job, "installed"))
		return UPS_INSTALLED;
	if (!strcmp(u->job, "ready") && u->job_release && !u->job_signed)
		return UPS_UNSIGNED;
	if (!strcmp(u->job, "error"))
		return UPS_FAILED;
	if (u->checking)
		return UPS_CHECKING;
	if (u->needs_token)
		return UPS_TOKEN;
	if (u->check_failed)
		return UPS_CHECK_FAILED;
	if (u->available[0])
		return u->avail_image ? UPS_AVAILABLE : UPS_NO_IMAGE;
	return UPS_CURRENT;
}

bool update_pending(const struct update_view *u)
{
	return u->known && u->available[0] && u->avail_image;
}

bool update_busy(const struct update_view *u)
{
	return u->known && (u->checking || !strcmp(u->job, "downloading") || !strcmp(u->job, "uploading") ||
			    !strcmp(u->job, "verifying") || !strcmp(u->job, "approving") || !strcmp(u->job, "installing"));
}

enum media_line media_line(bool known, bool busy, bool failed, bool on, bool pin)
{
	if (!known)
		return MEDIA_LINE_UNKNOWN;
	if (busy)
		return MEDIA_LINE_CHANGING;
	if (failed)
		return MEDIA_LINE_FAILED;
	if (!pin)
		return MEDIA_LINE_NO_PIN;
	return on ? MEDIA_LINE_ON : MEDIA_LINE_OFF;
}

bool media_can_change(bool known, bool busy, bool pin)
{
	return known && !busy && pin;
}

bool media_is_on(bool saved_on, int gadget)
{
	return gadget < 0 ? saved_on : gadget > 0;
}

bool media_failed_after_poll(bool failed, bool known, bool on, bool asked_on)
{
	return failed && !(known && on == asked_on);
}

int http_status_line(const unsigned char *buf, size_t len)
{
	/* "HTTP/" digit "." digit " " and three digits, then a space, a CR or the end */
	if (len < 12 || memcmp(buf, "HTTP/", 5) || buf[5] < '0' || buf[5] > '9' || buf[6] != '.' || buf[7] < '0' ||
	    buf[7] > '9' || buf[8] != ' ')
		return -1;
	for (size_t i = 9; i < 12; i++)
		if (buf[i] < '0' || buf[i] > '9')
			return -1;
	if (len > 12 && buf[12] != ' ' && buf[12] != '\r')
		return -1;
	return (buf[9] - '0') * 100 + (buf[10] - '0') * 10 + (buf[11] - '0');
}

enum color_word color_parse(const char *text)
{
	static const struct {
		const char *word;
		enum color_word value;
	} words[] = {
		{ "bt2020", COLOR_BT2020 }, { "bt709", COLOR_BT709 }, { "bt601", COLOR_BT601 }, { "srgb", COLOR_SRGB },
	};
	size_t i, n;

	if (!text)
		return COLOR_UNKNOWN;
	n = strcspn(text, "\n");
	for (i = 0; i < sizeof(words) / sizeof(words[0]); i++)
		if (n == strlen(words[i].word) && !strncmp(text, words[i].word, n))
			return words[i].value;
	return COLOR_UNKNOWN;
}

bool hdr_badge_update(struct hdr_badge *b, enum color_word word, uint32_t now)
{
	if (word == COLOR_BT2020) {
		b->on = true;
		b->unknown = false;
	} else if (word != COLOR_UNKNOWN) {
		b->on = false;
		b->unknown = false;
	} else if (b->on) {
		if (!b->unknown) {
			b->unknown = true;
			b->unknown_since = now;
		} else if (now - b->unknown_since >= HDR_KEEP_MS) {
			b->on = false;
			b->unknown = false;
		}
	}
	return b->on;
}

static bool all_in(const char *s, size_t min, size_t max, bool (*ok)(char))
{
	size_t n;

	if (!s)
		return false;
	for (n = 0; s[n]; n++)
		if (n >= max || !ok(s[n]))
			return false;
	return n >= min;
}

static bool is_digit(char c)
{
	return c >= '0' && c <= '9';
}

static bool is_hex(char c)
{
	return is_digit(c) || (c >= 'a' && c <= 'f');
}

static bool is_b64(char c)
{
	return is_digit(c) || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '+' || c == '/';
}

static bool is_comment(char c)
{
	return is_b64(c) ? c != '+' && c != '/' : c == '@' || c == '.' || c == '_' || c == ' ' || c == '-' || c == '?';
}

bool web_request_parse(const struct web_fields *f, struct web_request *out)
{
	struct web_request r;
	size_t len;

	memset(&r, 0, sizeof(r));
	if (!f || !f->kind || !f->has_expires)
		return false;
	if (!strcmp(f->kind, "ssh-key"))
		r.kind = WEB_SSH_KEY;
	else if (!strcmp(f->kind, "install"))
		r.kind = WEB_INSTALL;
	else
		return false;
	if (!all_in(f->id, 16, 16, is_hex) || !all_in(f->code, 6, 6, is_digit))
		return false;
	if (!(f->expires_at > 0 && f->expires_at < 1e12))     /* also false for NaN */
		return false;
	if (r.kind == WEB_SSH_KEY) {
		len = f->fingerprint ? strlen(f->fingerprint) : 0;
		if (len != 50 || strncmp(f->fingerprint, "SHA256:", 7) || !all_in(f->fingerprint + 7, 43, 43, is_b64))
			return false;
		if (!all_in(f->comment, 0, 64, is_comment))
			return false;
		snprintf(r.fingerprint, sizeof(r.fingerprint), "%s", f->fingerprint);
		snprintf(r.comment, sizeof(r.comment), "%s", f->comment);
	} else {
		if (!all_in(f->sha256, 64, 64, is_hex) || !f->has_size || f->size < 1 || f->size > 999999999999LL)
			return false;
		snprintf(r.sha256, sizeof(r.sha256), "%s", f->sha256);
		r.size = f->size;
	}
	snprintf(r.id, sizeof(r.id), "%s", f->id);
	snprintf(r.code, sizeof(r.code), "%s", f->code);
	r.expires_at = f->expires_at;
	*out = r;
	return true;
}

double boot_seconds(void)
{
	struct timespec ts;

	/* Only Linux has CLOCK_BOOTTIME; a desktop (the simulator, the tests) counts from its own start. */
#ifdef CLOCK_BOOTTIME
	clock_gettime(CLOCK_BOOTTIME, &ts);
#else
	clock_gettime(CLOCK_MONOTONIC, &ts);
#endif
	return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

int web_left(const struct web_request *r, double now)
{
	double left = r->expires_at - now;

	if (!(left > 0))
		return 0;
	return left > 86400 ? 86400 : (int)(left + 0.999999);
}

void format_left(char *buf, size_t len, int seconds)
{
	if (seconds >= 60)
		snprintf(buf, len, "%d min", (seconds + 59) / 60);
	else
		snprintf(buf, len, "%d s", seconds > 0 ? seconds : 0);
}

void format_code(char *buf, size_t len, const char *code)
{
	snprintf(buf, len, "%.3s %.3s", code, strlen(code) > 3 ? code + 3 : "");
}

void web_subject(char *buf, size_t len, const struct web_request *r)
{
	if (r->kind == WEB_SSH_KEY) {
		/* "SHA256:" then the first 8 and the last 6 of the digest: enough to tell two keys apart, short
		 * enough for one line next to the button. */
		const char *digest = r->fingerprint + 7;

		snprintf(buf, len, "SHA256:%.8s\u2026%s", digest, digest + 37);
	} else if (r->kind == WEB_INSTALL) {
		snprintf(buf, len, "sha256 %.16s", r->sha256);
	} else if (len) {
		buf[0] = '\0';
	}
}

void web_comment(char *buf, size_t len, const struct web_request *r)
{
	if (r->kind == WEB_SSH_KEY && r->comment[0]) {
		snprintf(buf, len, "\"%s\"", r->comment);
	} else if (r->kind == WEB_INSTALL) {
		long long tenth = (r->size * 10 + 500000) / 1000000;

		snprintf(buf, len, "%lld.%lld MB", tenth / 10, tenth % 10);
	} else if (len)
		buf[0] = '\0';
}

static char own_id[17];

void web_own_id_set(const char *id)
{
	snprintf(own_id, sizeof(own_id), "%s", id ? id : "");
}

bool web_is_own(const char *id)
{
	return own_id[0] && !strcmp(id, own_id);
}

bool web_own_accept(const struct web_request *r, double armed_at, double now, const char *sha256, long long size)
{
	if (!r || r->kind != WEB_INSTALL || !sha256 || !sha256[0] || size < 1)
		return false;
	if (!(now >= armed_at && now - armed_at <= WEB_ARM_MAX_S))
		return false;
	if (!(r->expires_at - WEB_LIFETIME >= armed_at - 1))   /* made after the hold (a second of slack) */
		return false;
	return !strcmp(r->sha256, sha256) && r->size == size;
}

bool web_keeps_awake(double first_seen, double now)
{
	return now - first_seen < WEB_AWAKE_S;
}

enum web_view web_view_hide(enum web_view v, const struct web_request *r, const char *later_id)
{
	if ((v == WEB_VIEW_CODE || v == WEB_VIEW_WAIT) && r && later_id && later_id[0] && !strcmp(r->id, later_id))
		return WEB_VIEW_NONE;
	return v;
}

static double own_until;

void web_own_expect(double until)
{
	own_until = until;
}

enum web_view web_view_of(const struct web_request *r, double now, bool locked, bool entering, const char *refused_id)
{
	if (!r || r->kind == WEB_NONE || !web_left(r, now) || web_is_own(r->id))
		return WEB_VIEW_NONE;
	if (r->kind == WEB_INSTALL && now < own_until)
		return WEB_VIEW_NONE;
	if (refused_id && !strcmp(r->id, refused_id))
		return WEB_VIEW_NONE;
	if (locked)
		return WEB_VIEW_NOTE;
	return entering ? WEB_VIEW_WAIT : WEB_VIEW_CODE;
}

void own_arm_hold(struct own_arm *a, double now)
{
	a->armed = true;
	a->at = now;
}

void own_arm_disarm(struct own_arm *a)
{
	a->armed = false;
}

bool own_arm_ok(const struct own_arm *a, double now)
{
	return a->armed && now >= a->at && now - a->at <= WEB_ARM_MAX_S;
}

void web_pace_dismiss(struct web_pace *p, double now)
{
	p->backoff = p->backoff > 0 ? p->backoff * 2 : WEB_BACKOFF_MIN;
	if (p->backoff > WEB_BACKOFF_MAX)
		p->backoff = WEB_BACKOFF_MAX;
	p->quiet_until = now + p->backoff;
}

void web_pace_reset(struct web_pace *p)
{
	p->backoff = 0;
	p->quiet_until = 0;
}

static int pulls_in_hour(const struct web_pace *p, double now)
{
	int i, n = 0;

	for (i = 0; i < p->n_pulls; i++)
		if (now - p->pulls[i] < 3600)
			n++;
	return n;
}

bool web_pace_pull_ok(const struct web_pace *p, double now)
{
	return now >= p->quiet_until && pulls_in_hour(p, now) < WEB_PULLS_PER_HOUR;
}

void web_pace_pulled(struct web_pace *p, double now)
{
	if (p->n_pulls == WEB_PULLS_PER_HOUR) {
		memmove(p->pulls, p->pulls + 1, sizeof(p->pulls[0]) * (WEB_PULLS_PER_HOUR - 1));
		p->n_pulls--;
	}
	p->pulls[p->n_pulls++] = now;
}

bool web_pace_lit_ok(const struct web_pace *p, double now)
{
	if (p->lit_used <= 0 || now < p->lit_from || now - p->lit_from >= 3600)
		return now >= p->quiet_until;
	return now >= p->quiet_until && p->lit_used < WEB_LIT_PER_HOUR;
}

void web_pace_lit(struct web_pace *p, double now, double seconds)
{
	if (p->lit_used <= 0 || now < p->lit_from || now - p->lit_from >= 3600) {
		p->lit_from = now;
		p->lit_used = 0;
	}
	p->lit_used += seconds;
}

bool web_chip_visible(const struct web_request *r, double now, bool locked, const char *refused_id)
{
	return web_view_of(r, now, locked, false, refused_id) == WEB_VIEW_CODE;
}

bool reset_gave_up(uint32_t erasing_ms)
{
	return erasing_ms >= RESET_GIVE_UP_MS;
}

bool reset_incomplete_due(bool marker, uint32_t since_start_ms)
{
	return marker && since_start_ms < RESET_INCOMPLETE_MS;
}

enum web_reset_result web_reset_result_of(const char *text)
{
	if (!text)
		return WRR_NONE;
	if (!strcmp(text, "running"))
		return WRR_RUNNING;
	if (!strcmp(text, "ok"))
		return WRR_OK;
	if (!strcmp(text, "failed"))
		return WRR_FAILED;
	return WRR_NONE;
}

enum web_reset_state web_reset_end_of(const char *step)
{
	static const char *const unchanged[] = { "stop-web", "totp" };
	static const char *const partial[] = { "approval", "passwords", "flag", "restart-kvmd", "restart-others" };
	size_t i;

	if (!step)
		return WR_FAILED;
	for (i = 0; i < sizeof(unchanged) / sizeof(unchanged[0]); i++)
		if (!strcmp(step, unchanged[i]))
			return WR_UNCHANGED;
	for (i = 0; i < sizeof(partial) / sizeof(partial[0]); i++)
		if (!strcmp(step, partial[i]))
			return WR_PARTIAL;
	if (!strcmp(step, "os-commit"))
		return WR_DONE;
	return WR_FAILED;
}

int web_reset_hold_pct(uint32_t held_ms)
{
	return held_ms >= WEB_RESET_HOLD_MS ? 100 : (int)(held_ms * 100 / WEB_RESET_HOLD_MS);
}

bool web_reset_hold_done(uint32_t held_ms)
{
	return held_ms >= WEB_RESET_HOLD_MS;
}

void web_reset_press(struct web_reset *w)
{
	if (w->state == WR_IDLE)
		w->state = WR_HOLDING;
}

void web_reset_release(struct web_reset *w)
{
	if (w->state == WR_HOLDING)
		w->state = WR_IDLE;
}

void web_reset_launch(struct web_reset *w, double now, bool launched)
{
	if (w->state != WR_HOLDING)
		return;
	w->started_at = now;
	w->saw_own = false;
	w->saw_foreign = false;
	w->state = launched ? WR_WORKING : WR_UNCHANGED;
	if (!launched)
		w->ended_at = now;
}

void web_reset_poll(struct web_reset *w, const struct web_reset_view *v, double now)
{
	/* "started" counts whole seconds, rounded down, and the start was read before the command ran: a record of this
	 * run has started >= the whole second of the start; a run before it has less. */
	bool fresh, joined;
	enum web_reset_state next = WR_WORKING;

	if (w->state != WR_WORKING)
		return;
	fresh = v->result != WRR_NONE && v->started >= (double)(long long)w->started_at;
	if (fresh)
		w->saw_own = true;
	else if (v->result == WRR_RUNNING && v->started < (double)(long long)w->started_at)
		w->saw_foreign = true;
	/* A run that was already going when the hold ended: its running record was read after the hold, and now its end,
	 * with no record of ours in between. Without that sight, an old run that ended in the hold's second would pass for
	 * ours while our own record is a few seconds away. */
	joined = !fresh && !w->saw_own && w->saw_foreign && (v->result == WRR_OK || v->result == WRR_FAILED) &&
		 v->at >= (double)(long long)w->started_at && now - w->started_at >= WEB_RESET_JOIN_S;
	if ((fresh || joined) && v->result == WRR_OK)
		next = WR_DONE;
	else if ((fresh || joined) && v->result == WRR_FAILED)
		next = web_reset_end_of(v->step);
	else if (now - w->started_at > WEB_RESET_GIVE_UP_S)
		next = WR_FAILED;
	if (next != WR_WORKING) {
		w->state = next;
		w->ended_at = now;
	}
}

bool web_reset_busy(const struct web_reset *w, double now)
{
	if (w->state == WR_HOLDING || w->state == WR_WORKING)
		return true;
	return w->state >= WR_DONE && now - w->ended_at < WEB_RESET_RESULT_S;
}

/* Reads digits only (no sign, no fraction), at most 10 of them, up to the next character. */
static bool read_seconds(const char **p, double *out)
{
	const char *q = *p;
	unsigned long long n = 0;

	while (*q >= '0' && *q <= '9' && q - *p <= 10)
		n = n * 10 + (unsigned)(*q++ - '0');
	if (q == *p || q - *p > 10)
		return false;
	*p = q;
	*out = (double)n;
	return true;
}

/* Reads [a-z0-9-]{1,max-1}, up to a closing quote (which is left). */
static bool read_word(const char **p, char *out, size_t max)
{
	size_t n = 0;

	while ((**p >= 'a' && **p <= 'z') || (**p >= '0' && **p <= '9') || **p == '-') {
		if (n + 1 >= max)
			return false;
		out[n++] = *(*p)++;
	}
	out[n] = '\0';
	return n > 0;
}

static bool skip_text(const char **p, const char *lit)
{
	size_t n = strlen(lit);

	if (strncmp(*p, lit, n))
		return false;
	*p += n;
	return true;
}

bool web_reset_parse(const char *text, struct web_reset_view *out)
{
	char result[16], step[sizeof(out->step)];
	double started, at;
	const char *p = text;

	out->result = WRR_NONE;
	if (!skip_text(&p, "{\"result\":\"") || !read_word(&p, result, sizeof(result)) ||
	    !skip_text(&p, "\",\"step\":\"") || !read_word(&p, step, sizeof(step)) ||
	    !skip_text(&p, "\",\"started\":") || !read_seconds(&p, &started) || !skip_text(&p, ",\"at\":") ||
	    !read_seconds(&p, &at) || !skip_text(&p, "}") || (*p == '\n' && p[1]) || (*p && *p != '\n'))
		return false;
	out->result = web_reset_result_of(result);
	if (out->result == WRR_NONE)
		return false;
	out->started = started;
	out->at = at;
	snprintf(out->step, sizeof(out->step), "%s", step);
	return true;
}

/* The view file is read as JSON of one flat object (and "last" one level down), in any key order and with any
 * white space between the tokens, but with nothing else: strings are plain (no escapes, 15 bytes at most), numbers
 * are digits with an optional fraction (no sign, no exponent), a key is not repeated and an unknown key is not
 * taken. */
struct jv {
	enum { J_NONE, J_STR, J_NUM, J_BOOL, J_NULL } t;
	char s[16];
	double n;
	bool whole;     /* a number written with no fraction */
	bool b;
};

/* digits[.digits]: at most 10 digits before the point and 17 after it (the first 9 count, the rest only have to be
 * digits). No sign, no exponent, no leading point. The daemon writes the boot seconds as Python prints a float
 * ("533765.008019", "1834.0", "1514.9935834359999": the shortest text that reads back as the same number, up to 17
 * fraction digits) or as a whole number. */
static bool read_decimal(const char **p, double *out, bool *whole)
{
	const char *q = *p;
	double n = 0, scale = 1;
	int digits = 0;

	for (; *q >= '0' && *q <= '9' && digits <= 10; digits++)
		n = n * 10 + (*q++ - '0');
	if (digits < 1 || digits > 10)
		return false;
	*whole = true;
	if (*q == '.') {
		int frac = 0;

		q++;
		for (; *q >= '0' && *q <= '9' && frac <= 17; frac++, q++) {
			if (frac < 9) {
				scale /= 10;
				n += (*q - '0') * scale;
			}
		}
		if (frac < 1 || frac > 17)
			return false;
		*whole = false;
	}
	*p = q;
	*out = n;
	return true;
}

static void json_ws(const char **p)
{
	while (**p == ' ' || **p == '\t' || **p == '\r' || **p == '\n')
		(*p)++;
}

/* A string of the file: the opening quote is read here, the closing one too. */
static bool json_string(const char **p, char *out, size_t max)
{
	size_t n = 0;

	if (**p != '"')
		return false;
	(*p)++;
	while (**p != '"') {
		if ((unsigned char)**p < 0x20 || **p == '\\' || n + 1 >= max)
			return false;
		out[n++] = *(*p)++;
	}
	out[n] = '\0';
	(*p)++;
	return true;
}

static bool json_scalar(const char **p, struct jv *v)
{
	memset(v, 0, sizeof(*v));
	if (**p == '"') {
		v->t = J_STR;
		return json_string(p, v->s, sizeof(v->s));
	}
	if (skip_text(p, "null")) {
		v->t = J_NULL;
		return true;
	}
	if (skip_text(p, "true") || skip_text(p, "false")) {
		v->t = J_BOOL;
		v->b = (*p)[-1] == 'e' && (*p)[-2] == 'u';   /* "true", not "false" */
		return true;
	}
	v->t = J_NUM;
	return read_decimal(p, &v->n, &v->whole);
}

/* Reads "{ "key": value, ... }": every key must be one of keys, once. Calls take(index, value) for each scalar; a
 * value that is an object goes to sub (only for nested[index]), which reads it the same way. */
struct jmember {
	const char *key;
	struct jv v;
	bool seen, is_object;
};

static bool json_members(const char **p, struct jmember *m, size_t count, bool (*nested)(const char **, void *),
			 void *arg, size_t nested_index)
{
	char key[16];
	size_t i;

	json_ws(p);
	if (*(*p)++ != '{')
		return false;
	for (;;) {
		json_ws(p);
		if (!json_string(p, key, sizeof(key)))
			return false;
		for (i = 0; i < count && strcmp(key, m[i].key); i++)
			;
		if (i == count || m[i].seen)
			return false;
		m[i].seen = true;
		json_ws(p);
		if (*(*p)++ != ':')
			return false;
		json_ws(p);
		if (**p == '{') {
			if (i != nested_index || !nested || !nested(p, arg))
				return false;
			m[i].is_object = true;
		} else if (!json_scalar(p, &m[i].v)) {
			return false;
		}
		json_ws(p);
		if (**p == ',') {
			(*p)++;
			continue;
		}
		return *(*p)++ == '}';
	}
}

/* A whole count, 0 to 9999, from a number of the file. */
static bool jv_count(const struct jv *v, int *out)
{
	if (v->t != J_NUM || !v->whole || v->n > 9999)
		return false;
	*out = (int)v->n;
	return true;
}

static bool br_last_object(const char **p, void *arg)
{
	struct button_recovery_view *v = arg;
	struct jmember m[] = { { .key = "result" }, { .key = "reason" }, { .key = "at" } };

	if (!json_members(p, m, 3, NULL, NULL, 3) || !m[0].seen || !m[2].seen || m[0].v.t != J_STR ||
	    m[2].v.t != J_NUM)
		return false;
	if (!strcmp(m[0].v.s, "second"))
		v->last = BRL_SECOND;
	else if (!strcmp(m[0].v.s, "confirmed"))
		v->last = BRL_CONFIRMED;
	else if (!strcmp(m[0].v.s, "refused"))
		v->last = BRL_REFUSED;
	else if (!strcmp(m[0].v.s, "none"))
		v->last = BRL_NONE_RESULT;
	else
		return false;
	v->reason = BRR_NONE;
	if (m[1].seen) {
		/* Missing, null and "" all mean no reason; any other word must be a known one. */
		if (m[1].v.t == J_STR && m[1].v.s[0]) {
			if (!strcmp(m[1].v.s, "two"))
				v->reason = BRR_TWO;
			else if (!strcmp(m[1].v.s, "count"))
				v->reason = BRR_COUNT;
			else if (!strcmp(m[1].v.s, "expired"))
				v->reason = BRR_EXPIRED;
			else
				return false;
		} else if (m[1].v.t != J_NULL && !(m[1].v.t == J_STR && !m[1].v.s[0])) {
			return false;
		}
	}
	v->last_at = m[2].v.n;
	return true;
}

bool button_recovery_parse(const char *text, struct button_recovery_view *out)
{
	struct button_recovery_view v;
	struct jmember m[] = { { .key = "phase" },   { .key = "until" },     { .key = "presses" },
			       { .key = "asking" },  { .key = "confirmed" }, { .key = "last" } };
	const char *p = text;
	size_t i;

	memset(&v, 0, sizeof(v));
	memset(out, 0, sizeof(*out));
	if (!json_members(&p, m, 6, br_last_object, &v, 5))
		return false;
	json_ws(&p);
	if (*p)
		return false;
	for (i = 0; i < 6; i++)
		if (!m[i].seen)
			return false;
	if (m[0].v.t != J_STR)
		return false;
	if (!strcmp(m[0].v.s, "resetting"))
		v.phase = BRP_RESETTING;
	else if (!strcmp(m[0].v.s, "open"))
		v.phase = BRP_OPEN;
	else if (!strcmp(m[0].v.s, "closed"))
		v.phase = BRP_CLOSED;
	else
		return false;
	/* The end is a number only while open, and null otherwise. */
	if (v.phase == BRP_OPEN) {
		if (m[1].v.t != J_NUM)
			return false;
		v.until = m[1].v.n;
		v.has_until = true;
	} else if (m[1].v.t != J_NULL) {
		return false;
	}
	if (!jv_count(&m[2].v, &v.presses) || !jv_count(&m[3].v, &v.asking) || m[4].v.t != J_BOOL)
		return false;
	v.confirmed = m[4].v.b;
	/* Claims and a confirmation belong to an open window. */
	if (v.phase != BRP_OPEN && (v.asking || v.confirmed))
		return false;
	if (!m[5].is_object) {
		if (m[5].v.t != J_NULL)
			return false;
		v.last = BRL_NULL;
		v.reason = BRR_NONE;
		v.last_at = 0;
	}
	*out = v;
	return true;
}

/* A refusal the person may still be looking at: at most BR_REFUSAL_S old, and not from the future. */
static bool br_refusal_recent(const struct button_recovery_view *v, double now)
{
	double age = now - v->last_at;

	return v->last == BRL_REFUSED && age >= -1 && age <= BR_REFUSAL_S;
}

enum br_state button_recovery_state(const struct button_recovery_view *v, double now)
{
	/* Resetting has no end of its own (until is null); the end of an open window is the file's until. */
	if (v->phase == BRP_RESETTING)
		return v->resetting_since > 0 && now - v->resetting_since > BR_RESETTING_GIVE_UP_S ? BR_HIDDEN : BR_RESETTING;
	if (v->phase != BRP_OPEN || !v->has_until || !(v->until > now))
		return BR_HIDDEN;
	if (v->confirmed)
		return BR_CONFIRMED;
	if (v->presses > 0)
		return BR_PRESSING;
	if (br_refusal_recent(v, now) && v->reason == BRR_TWO)
		return BR_TWO;
	if (br_refusal_recent(v, now) && v->reason == BRR_COUNT)
		return BR_COUNT;
	return v->asking >= 1 ? BR_ASKING : BR_OPEN;
}

int button_recovery_left(const struct button_recovery_view *v, double now)
{
	double left = v->until - now;

	if (!v->has_until || !(left > 0))
		return 0;
	return left > BR_WINDOW_S ? BR_WINDOW_S : (int)(left + 0.999999);
}

bool reset_held_shown(uint32_t held_ms, bool recovery_open)
{
	return held_ms > 0 && (!recovery_open || held_ms >= BR_PRESS_MAX_MS);
}

double button_recovery_resetting_since(double since, const struct button_recovery_view *prev,
				       const struct button_recovery_view *cur, double now)
{
	if (cur->phase != BRP_RESETTING)
		return 0;
	/* A new gesture clears last: a new reset, counted from the start. */
	if (since == 0 || (prev->last != BRL_NULL && cur->last == BRL_NULL))
		return now;
	return since;
}

bool button_recovery_same_event(const struct button_recovery_view *a, const struct button_recovery_view *b)
{
	return a->phase == b->phase && a->last == b->last && a->reason == b->reason && a->last_at == b->last_at &&
	       !(b->asking > 0 && a->asking == 0) && !(b->presses > 0 && a->presses == 0);
}

void web_reset_ack(struct web_reset *w)
{
	if (w->state >= WR_DONE)
		w->state = WR_IDLE;
}

static bool ml_id_ok(const char *s)
{
	size_t n = 0;

	if (!s || !s[0])
		return false;
	for (; s[n]; n++) {
		unsigned char c = (unsigned char)s[n];

		if (!((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '-' ||
		      c == '_'))
			return false;
	}
	return n <= 32;
}

static bool ml_ip_ok(const char *s)
{
	size_t n = 0;

	if (!s)
		return false;
	for (; s[n]; n++) {
		unsigned char c = (unsigned char)s[n];

		if (!((c >= '0' && c <= '9') || (c >= 'A' && c <= 'F') || (c >= 'a' && c <= 'f') || c == '.' ||
		      c == ':'))
			return false;
	}
	return n <= 45;
}

static bool ml_read_bool(const char **p, bool *out)
{
	if (skip_text(p, "true")) {
		*out = true;
		return true;
	}
	if (skip_text(p, "false")) {
		*out = false;
		return true;
	}
	return false;
}

static bool ml_read_uint(const char **p, unsigned long long max_val, unsigned long long *out)
{
	const char *q = *p;
	unsigned long long n = 0;

	if (*q < '0' || *q > '9')
		return false;
	while (*q >= '0' && *q <= '9') {
		unsigned d = (unsigned)(*q++ - '0');

		if (n > (max_val - d) / 10)
			return false;
		n = n * 10 + d;
	}
	*p = q;
	*out = n;
	return true;
}

bool ml_status_parse(const char *text, struct ml_status *out)
{
	struct ml_status s;
	unsigned long long width, height, fps, kbps, rtt_ms, gaps, pair_seq, pair_expires;
	const char *p = text;

	memset(&s, 0, sizeof(s));
	memset(out, 0, sizeof(*out));
	if (!text)
		return false;
	if (!skip_text(&p, "{\"running\":") || !ml_read_bool(&p, &s.running) ||
	    !skip_text(&p, ",\"active\":") || !ml_read_bool(&p, &s.active) ||
	    !skip_text(&p, ",\"width\":") || !ml_read_uint(&p, 16384, &width) ||
	    !skip_text(&p, ",\"height\":") || !ml_read_uint(&p, 16384, &height) ||
	    !skip_text(&p, ",\"fps\":") || !ml_read_uint(&p, 240, &fps) ||
	    !skip_text(&p, ",\"kbps\":") || !ml_read_uint(&p, 500000, &kbps) ||
	    !skip_text(&p, ",\"rtt_ms\":") || !ml_read_uint(&p, 60000, &rtt_ms) ||
	    !skip_text(&p, ",\"gaps\":") || !ml_read_uint(&p, 1000000, &gaps) ||
	    !skip_text(&p, ",\"pair_seq\":") || !ml_read_uint(&p, 0xffffffffULL, &pair_seq) ||
	    !skip_text(&p, ",\"pair_id\":") || !json_string(&p, s.pair.id, sizeof(s.pair.id)) ||
	    !skip_text(&p, ",\"pair_ip\":") || !json_string(&p, s.pair.ip, sizeof(s.pair.ip)) ||
	    !skip_text(&p, ",\"pair_expires\":") || !ml_read_uint(&p, 9999999999ULL, &pair_expires) ||
	    !skip_text(&p, "}") || (*p == '\n' && p[1]) || (*p && *p != '\n'))
		return false;
	if (!ml_ip_ok(s.pair.ip))
		return false;
	if (pair_seq > 0) {
		if (!ml_id_ok(s.pair.id) || pair_expires == 0)
			return false;
		s.pair.pending = true;
		s.pair.seq = (unsigned)pair_seq;
		s.pair.expires_at = (double)pair_expires;
	} else {
		s.pair.id[0] = '\0';
		s.pair.ip[0] = '\0';
	}
	s.width = (int)width;
	s.height = (int)height;
	s.fps = (int)fps;
	s.kbps = (int)kbps;
	s.rtt_ms = (int)rtt_ms;
	s.gaps = (int)gaps;
	*out = s;
	return true;
}

void format_moonlight(char *buf, size_t len, const struct state *st, enum lang lang)
{
	const char *mode;

	(void)lang;
	if (!len)
		return;
	switch (st->ml_mode) {
	case ML_RGB:
		mode = "RGB 4:4:4";
		break;
	case ML_DVBM:
		mode = "DVBM";
		break;
	case ML_NORMAL:
		mode = "NORMAL";
		break;
	case ML_OFF:
	default:
		buf[0] = '\0';
		return;
	}
	if (st->ml_session && st->ml_kbps > 0) {
		int mbps = (st->ml_kbps + 500) / 1000;

		if (mbps < 1)
			mbps = 1;
		snprintf(buf, len, "ML · %s · %d Mb/s", mode, mbps);
	} else {
		snprintf(buf, len, "ML · %s", mode);
	}
}

int ml_pair_left(const struct ml_pair *p, double now)
{
	double left;

	if (!p || !p->pending)
		return 0;
	left = p->expires_at - now;
	if (!(left > 0))
		return 0;
	return left > ML_PAIR_TIMEOUT_S ? ML_PAIR_TIMEOUT_S : (int)(left + 0.999999);
}

enum ml_pair_view ml_pair_view_of(const struct ml_pair *p, double now, bool locked, bool entering, unsigned dismissed_seq)
{
	if (!p || !p->pending || !p->seq || !ml_id_ok(p->id) || !ml_pair_left(p, now))
		return MLP_NONE;
	if (locked)
		return MLP_NOTE;
	if (dismissed_seq && p->seq == dismissed_seq)
		return MLP_NONE;
	return entering ? MLP_WAIT : MLP_PROMPT;
}

bool ml_pin_format(char *buf, size_t len, unsigned seq, const char *id, const char *pin)
{
	int n;

	if (!buf || !len || !seq || !ml_id_ok(id) || !pin_valid(pin))
		return false;
	n = snprintf(buf, len, "%u %s %s\n", seq, id, pin);
	return n > 0 && (size_t)n < len;
}

bool ml_capture_busy(bool ml_session, enum ml_mode mode)
{
	return ml_session || mode == ML_RGB;
}
