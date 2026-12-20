/* Tests of the pure functions: touch and pixel mapping, text formats. */
#include <stdio.h>
#include <string.h>

#include <pthread.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

#include "btnread.h"
#include "i18n.h"
#include "logic.h"
#include "pvshm.h"
#include "settings.h"

static int failures;

#define CHECK(cond)                                                              \
	do {                                                                     \
		if (!(cond)) {                                                   \
			fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond); \
			failures++;                                              \
		}                                                                \
	} while (0)

#define CHECK_STR(got, want) CHECK(strcmp((got), (want)) == 0)

static void test_touch(void)
{
	int x, y;

	/* Panel origin (top of the standing panel, left edge) is the screen's top right corner. */
	touch_to_screen(0, 0, 180, 454, &x, &y);
	CHECK(x == SCREEN_W - 1 && y == 0);
	/* Far end of the long side is the screen's left edge. */
	touch_to_screen(180, 454, 180, 454, &x, &y);
	CHECK(x == 0 && y == SCREEN_H - 1);
	/* Out of range values stay on the screen. */
	touch_to_screen(-5, 999, 180, 454, &x, &y);
	CHECK(x == 0 && y == 0);
}

static void test_fb(void)
{
	/* Screen top left is the panel's bottom left: the boot pictures read bottom to top. */
	CHECK(screen_to_fb(0, 0, 720) == (size_t)(PANEL_H - 1) * 720);
	/* Screen top right is the panel's top left. */
	CHECK(screen_to_fb(SCREEN_W - 1, 0, 720) == 0);
	/* Screen bottom left is the panel's bottom right. */
	CHECK(screen_to_fb(0, SCREEN_H - 1, 720) == (size_t)(PANEL_H - 1) * 720 + (PANEL_W - 1) * 4);
}

static void test_formats(void)
{
	struct tm tm = { .tm_year = 126, .tm_mon = 11, .tm_mday = 7, .tm_wday = 1, .tm_hour = 7, .tm_min = 5 };
	struct state st = { .hdmi_signal = true, .hdmi_width = 3840, .hdmi_height = 2160 };
	char buf[64];

	format_date(buf, sizeof(buf), &tm, LANG_EN);
	CHECK_STR(buf, "MON 07 DEC");
	format_date(buf, sizeof(buf), &tm, LANG_PT);
	CHECK_STR(buf, "SEG 07 DEZ");
	format_time(buf, sizeof(buf), &tm);
	CHECK_STR(buf, "07:05");
	format_uptime(buf, sizeof(buf), 3 * 86400 + 4 * 3600 + 59, LANG_EN);
	CHECK_STR(buf, "3 days 4 h");
	format_uptime(buf, sizeof(buf), 3 * 86400 + 4 * 3600 + 59, LANG_PT);
	CHECK_STR(buf, "3 dias 4 h");
	format_uptime(buf, sizeof(buf), 86400, LANG_EN);
	CHECK_STR(buf, "1 day 0 h");
	format_uptime(buf, sizeof(buf), 5 * 3600 + 12 * 60, LANG_EN);
	CHECK_STR(buf, "5 h 12 min");
	format_uptime(buf, sizeof(buf), 59, LANG_EN);
	CHECK_STR(buf, "0 min");
	format_uptime_short(buf, sizeof(buf), 3 * 86400 + 4 * 3600 + 59);
	CHECK_STR(buf, "3 d 4 h");
	format_uptime_short(buf, sizeof(buf), 5 * 3600 + 12 * 60);
	CHECK_STR(buf, "5 h 12 min");
	format_hdmi(buf, sizeof(buf), &st, LANG_PT);
	CHECK_STR(buf, "HDMI 3840×2160");
	st.hdmi_signal = false;
	format_hdmi(buf, sizeof(buf), &st, LANG_EN);
	CHECK_STR(buf, "NO SIGNAL");
	format_hdmi(buf, sizeof(buf), &st, LANG_PT);
	CHECK_STR(buf, "SEM SINAL");
	format_link(buf, sizeof(buf), 1000);
	CHECK_STR(buf, "1 Gb/s");
	format_link(buf, sizeof(buf), 100);
	CHECK_STR(buf, "100 Mb/s");
	format_link(buf, sizeof(buf), 2500);
	CHECK_STR(buf, "2.5 Gb/s");
	format_link(buf, sizeof(buf), -1);
	CHECK_STR(buf, "");
	CHECK(signal_bars(-27) == 4 && signal_bars(-60) == 3 && signal_bars(-70) == 2 && signal_bars(-90) == 1);
	CHECK(signal_bars(0) == 0);
	{
		char good[] = "1\tLinux\t6.1.172\tGPL-2.0\n", rest[] = "0\tzlib\t\tZlib", bad[] = "1\tLinux";
		struct credit c;

		CHECK(credit_parse(good, &c) && c.main);
		CHECK_STR(c.name, "Linux");
		CHECK_STR(c.version, "6.1.172");
		CHECK_STR(c.license, "GPL-2.0");
		CHECK(credit_parse(rest, &c) && !c.main && !c.version[0]);
		CHECK(!credit_parse(bad, &c));
	}
	{
		char h[65], big[200];

		sha256_hex("", 0, h);
		CHECK_STR(h, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
		sha256_hex("abc", 3, h);
		CHECK_STR(h, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
		/* 56 bytes: the padding takes a second block */
		sha256_hex("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq", 56, h);
		CHECK_STR(h, "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
		memset(big, 'a', sizeof(big));
		sha256_hex(big, sizeof(big), h);
		CHECK_STR(h, "c2a908d98f5df987ade41b5fce213067efbcc21ef2240212a41e54b5e7c28ae5");
		CHECK(pin_valid("0123") && !pin_valid("012") && !pin_valid("01234") && !pin_valid("12a4"));
		pin_hash("00ff", "1234", h);
		sha256_hex("00ff:1234", 9, big);
		CHECK_STR(h, big);
	}
	CHECK(signal_percent(-41) == 100);
	CHECK(signal_percent(-59) == 82);
	CHECK(signal_percent(-100) == 0 && signal_percent(-120) == 0 && signal_percent(0) == 0);
	CHECK(refresh_hz(148500000ULL, 2200, 1125) == 60);
	CHECK(refresh_hz(594000000ULL, 4400, 2250) == 60);
	CHECK(refresh_hz(0, 2200, 1125) == 0 && refresh_hz(148500000ULL, 0, 1125) == 0);
	CHECK(hdmi_out_open(0, true) && !hdmi_out_open(2, false) && hdmi_out_open(3, false) && !hdmi_out_open(3, true));
	CHECK(jpeg_scale_denom(3840, 2160, 320, 180) == 8);
	CHECK(jpeg_scale_denom(1920, 1080, 320, 180) == 4);
	CHECK(jpeg_scale_denom(640, 480, 320, 180) == 2);
	CHECK(jpeg_scale_denom(320, 180, 320, 180) == 1);
	{
		int x, y, w, h;

		fit_inside(3840, 2160, 320, 180, &x, &y, &w, &h);
		CHECK(x == 0 && y == 0 && w == 320 && h == 180);
		fit_inside(640, 480, 320, 180, &x, &y, &w, &h);
		CHECK(w == 240 && h == 180 && x == 40 && y == 0);
		fit_inside(1920, 600, 320, 180, &x, &y, &w, &h);
		CHECK(w == 320 && h == 100 && x == 0 && y == 40);
	}
	{
		static const unsigned char ping[] = { 0x89, 0x02, 'h', 'i' };
		static const unsigned char mid[] = { 0x81, 126, 0x01, 0x00 };
		static const unsigned char masked[] = { 0x81, 0x81, 1, 2, 3, 4, 'x' };
		static const unsigned char huge[] = { 0x82, 127, 0, 0, 0, 1, 0, 0, 0, 0 };
		unsigned char out[16];
		int op;
		size_t off, n;

		CHECK(ws_frame_parse(ping, 1, &op, &off, &n) == 0);
		CHECK(ws_frame_parse(ping, 3, &op, &off, &n) == 0);
		CHECK(ws_frame_parse(ping, 4, &op, &off, &n) == 4 && op == WS_PING && off == 2 && n == 2);
		CHECK(ws_frame_parse(mid, 4, &op, &off, &n) == 0);
		CHECK(ws_frame_parse(masked, 7, &op, &off, &n) == WS_BAD);
		CHECK(ws_frame_parse(huge, 10, &op, &off, &n) == WS_BAD);
		CHECK(ws_frame_make(out, WS_PONG, (const unsigned char *)"hi", 2, (const unsigned char *)"\x01\x02\x03\x04") == 8);
		CHECK(out[0] == 0x8A && out[1] == 0x82 && out[6] == ('h' ^ 1) && out[7] == ('i' ^ 2));
	}
	CHECK(signal_bars_percent(82) == 4 && signal_bars_percent(55) == 3 && signal_bars_percent(40) == 2);
	CHECK(signal_bars_percent(10) == 1);
	CHECK(wifi_password_ok(SEC_OPEN, ""));
	CHECK(!wifi_password_ok(SEC_OPEN, "x"));
	CHECK(!wifi_password_ok(SEC_PSK, "1234567"));
	CHECK(wifi_password_ok(SEC_PSK, "12345678"));
	CHECK(wifi_password_ok(SEC_SAE, "a b~c{d}e"));
	CHECK(!wifi_password_ok(SEC_PSK, "senha\x7fmuito"));
	CHECK(!wifi_password_ok(SEC_PSK, "çãoçãoçã"));
	CHECK(!wifi_password_ok(SEC_OTHER, "12345678"));
	tail_copy(buf, sizeof(buf), "short", 18);
	CHECK_STR(buf, "short");
	tail_copy(buf, sizeof(buf), "abcdefghij", 5);
	CHECK_STR(buf, "…ghij");
	tail_copy(buf, sizeof(buf), "••••••", 4);
	CHECK_STR(buf, "…•••");
	{
		enum lang lang = LANG_EN;

		CHECK(lang_parse("pt", &lang) && lang == LANG_PT);
		CHECK(!lang_parse("xx", &lang) && lang == LANG_PT);
		CHECK_STR(lang_code(LANG_EN), "en");
	}
	upper_copy(buf, 5, "example");
	CHECK_STR(buf, "EXAM");
	CHECK(!clock_is_set(0));
	CHECK(clock_is_set(1796688000));
}

/* The printf conversions of a text, in order ("%d%s"); "%%" is not one. */
static void conversions(const char *t, char *out, size_t size)
{
	size_t n = 0;

	for (; *t; t++) {
		if (*t != '%')
			continue;
		if (t[1] == '%') {
			t++;
			continue;
		}
		while (*++t && !strchr("diouxXcspfgeEG", *t))
			if (n + 1 < size)
				out[n++] = *t;
		if (*t && n + 1 < size)
			out[n++] = *t;
		if (!*t)
			break;
	}
	out[n] = '\0';
}

/* Every text has both languages, with the same printf conversions (a wrong one is undefined behaviour). */
static void test_texts(void)
{
	char en[32], other[32];
	int id, lang;

	for (lang = 0; lang < LANG_COUNT; lang++) {
		i18n_set((enum lang)lang);
		for (id = 0; id < T_COUNT; id++)
			CHECK(tx((enum text)id) && tx((enum text)id)[0]);
	}
	for (id = 0; id < T_COUNT; id++) {
		i18n_set(LANG_EN);
		conversions(tx((enum text)id), en, sizeof(en));
		for (lang = 0; lang < LANG_COUNT; lang++) {
			i18n_set((enum lang)lang);
			conversions(tx((enum text)id), other, sizeof(other));
			if (strcmp(en, other))
				fprintf(stderr, "text %d: \"%s\" against \"%s\"\n", id, en, other);
			CHECK(!strcmp(en, other));
		}
	}
	i18n_set(LANG_EN);
}

/* The Web access reset: hold 2 s, follow root's status, never show an earlier run's result. */
static struct web_reset_view wrv(enum web_reset_result r, double started)
{
	struct web_reset_view v = { .result = r, .started = started, .at = started };

	return v;
}

static void test_web_reset_hold(void)
{
	struct web_reset w = { 0 };

	CHECK(web_reset_hold_pct(0) == 0);
	CHECK(web_reset_hold_pct(1000) == 50);
	CHECK(web_reset_hold_pct(1999) == 99);
	CHECK(web_reset_hold_pct(2000) == 100);
	CHECK(web_reset_hold_pct(60000) == 100);
	CHECK(!web_reset_hold_done(1999));
	CHECK(web_reset_hold_done(2000));
	/* A finger that leaves before 2 s cancels; nothing starts */
	web_reset_press(&w);
	CHECK(w.state == WR_HOLDING);
	web_reset_release(&w);
	CHECK(w.state == WR_IDLE);
	/* A release outside the hold changes nothing */
	web_reset_release(&w);
	CHECK(w.state == WR_IDLE);
}

static void test_web_reset_status(void)
{
	struct web_reset w = { 0 };
	struct web_reset_view v;

	CHECK(web_reset_result_of("running") == WRR_RUNNING);
	CHECK(web_reset_result_of("ok") == WRR_OK);
	CHECK(web_reset_result_of("failed") == WRR_FAILED);
	CHECK(web_reset_result_of("OK") == WRR_NONE);
	CHECK(web_reset_result_of("") == WRR_NONE);
	CHECK(web_reset_result_of(NULL) == WRR_NONE);

	/* Pressed at boot second 1000.4, held to 1002.4: running, then ok */
	web_reset_press(&w);
	web_reset_launch(&w, 1002.4, true);
	CHECK(w.state == WR_WORKING);
	v = wrv(WRR_NONE, 0);
	web_reset_poll(&w, &v, 1003);
	CHECK(w.state == WR_WORKING);
	v = wrv(WRR_RUNNING, 1002);
	web_reset_poll(&w, &v, 1004);
	CHECK(w.state == WR_WORKING);
	v = wrv(WRR_OK, 1020);
	web_reset_poll(&w, &v, 1021);
	CHECK(w.state == WR_DONE);
	/* Done stays until OK, whatever the file says later */
	v = wrv(WRR_FAILED, 1030);
	web_reset_poll(&w, &v, 1031);
	CHECK(w.state == WR_DONE);
	web_reset_ack(&w);
	CHECK(w.state == WR_IDLE);

	/* The failure of this run */
	web_reset_press(&w);
	web_reset_launch(&w, 2000.9, true);
	v = wrv(WRR_FAILED, 2010);
	web_reset_poll(&w, &v, 2011);
	CHECK(w.state == WR_FAILED);
	web_reset_ack(&w);
	CHECK(w.state == WR_IDLE);
	web_reset_ack(&w);
	CHECK(w.state == WR_IDLE);
}

static void test_web_reset_stale(void)
{
	struct web_reset w = { 0 };
	struct web_reset_view v;

	/* The file of an earlier run (ok, failed or even running) is not this run's result */
	web_reset_press(&w);
	web_reset_launch(&w, 5000.5, true);
	v = wrv(WRR_OK, 4000);
	web_reset_poll(&w, &v, 5001);
	CHECK(w.state == WR_WORKING);
	v = wrv(WRR_FAILED, 4999);
	web_reset_poll(&w, &v, 5002);
	CHECK(w.state == WR_WORKING);
	/* A run that started before ours and ended in the second of the hold (one root started from SSH) is not ours */
	v = wrv(WRR_OK, 4990);
	v.at = 5000;
	web_reset_poll(&w, &v, 5003);
	CHECK(w.state == WR_WORKING);
	/* The file counts whole seconds: a run that started in the second of the press is not older than the press */
	v = wrv(WRR_OK, 5000);
	v.at = 5003;
	web_reset_poll(&w, &v, 5003);
	CHECK(w.state == WR_DONE);
	/* A device that restarted since: seconds since boot start over, so an old "at" is always below */
	web_reset_ack(&w);
	web_reset_press(&w);
	web_reset_launch(&w, 30, true);
	v = wrv(WRR_OK, 12);
	web_reset_poll(&w, &v, 31);
	CHECK(w.state == WR_WORKING);
}

/* A failed run is told apart by its step, the first one that failed (web-reset keeps the first). */
static void test_web_reset_end(void)
{
	static const struct {
		const char *step;
		enum web_reset_state end;
	} ends[] = {
		{ "stop-web", WR_UNCHANGED }, { "totp", WR_UNCHANGED },
		{ "approval", WR_PARTIAL }, { "passwords", WR_PARTIAL }, { "flag", WR_PARTIAL },
		{ "restart-kvmd", WR_PARTIAL }, { "restart-others", WR_PARTIAL },
		{ "start-sockets", WR_FAILED }, { "restart-extras", WR_FAILED }, { "start-web", WR_FAILED },
		{ "killed", WR_FAILED }, { "start", WR_FAILED }, { "", WR_FAILED }, { "something-new", WR_FAILED },
		{ "os-commit", WR_DONE },       /* the web is back and every file is cleared: only the last step failed */
	};
	size_t i;
	struct web_reset w;
	struct web_reset_view v;

	CHECK(web_reset_end_of(NULL) == WR_FAILED);
	for (i = 0; i < sizeof(ends) / sizeof(ends[0]); i++) {
		memset(&w, 0, sizeof(w));
		memset(&v, 0, sizeof(v));
		web_reset_press(&w);
		web_reset_launch(&w, 100, true);
		v.result = WRR_FAILED;
		v.started = 100;
		v.at = 105;
		snprintf(v.step, sizeof(v.step), "%s", ends[i].step);
		web_reset_poll(&w, &v, 106);
		CHECK(w.state == ends[i].end);
		/* every end goes back to idle on OK */
		if (w.state != WR_DONE) {
			web_reset_ack(&w);
			CHECK(w.state == WR_IDLE);
		}
	}
	/* A stale failed file never decides the end */
	memset(&w, 0, sizeof(w));
	web_reset_press(&w);
	web_reset_launch(&w, 500, true);
	v.started = 400;
	v.at = 450;
	snprintf(v.step, sizeof(v.step), "totp");
	web_reset_poll(&w, &v, 501);
	CHECK(w.state == WR_WORKING);
}

/* The screen stays on a result for a while: going home or to sleep in the tick after it would hide it. */
static void test_web_reset_busy(void)
{
	struct web_reset w = { 0 };
	struct web_reset_view v;

	CHECK(!web_reset_busy(&w, 100));
	web_reset_press(&w);
	CHECK(web_reset_busy(&w, 100));
	web_reset_launch(&w, 100, true);
	/* A long run, the give-up at 330 s included: still busy while it runs */
	CHECK(web_reset_busy(&w, 100 + WEB_RESET_GIVE_UP_S));
	v = wrv(WRR_RUNNING, 100);
	web_reset_poll(&w, &v, 100 + WEB_RESET_GIVE_UP_S + 1);
	CHECK(w.state == WR_FAILED);
	/* The result is counted from when it came, not from the last touch */
	CHECK(web_reset_busy(&w, 100 + WEB_RESET_GIVE_UP_S + 1));
	CHECK(web_reset_busy(&w, 100 + WEB_RESET_GIVE_UP_S + 1 + WEB_RESET_RESULT_S - 1));
	CHECK(!web_reset_busy(&w, 100 + WEB_RESET_GIVE_UP_S + 1 + WEB_RESET_RESULT_S));
	/* The same for a done and for a start that failed at once */
	web_reset_ack(&w);
	CHECK(!web_reset_busy(&w, 1000));
	web_reset_press(&w);
	web_reset_launch(&w, 2000, true);
	v = wrv(WRR_OK, 2000);
	web_reset_poll(&w, &v, 2040);
	CHECK(w.state == WR_DONE);
	CHECK(web_reset_busy(&w, 2040 + WEB_RESET_RESULT_S - 1));
	CHECK(!web_reset_busy(&w, 2040 + WEB_RESET_RESULT_S));
	web_reset_ack(&w);
	web_reset_press(&w);
	web_reset_launch(&w, 3000, false);
	CHECK(web_reset_busy(&w, 3001));
	CHECK(!web_reset_busy(&w, 3000 + WEB_RESET_RESULT_S));
	web_reset_ack(&w);
	CHECK(!web_reset_busy(&w, 3001));
}

/* The status file, as the strict reader takes it: the output of web-reset or nothing. */
static void test_web_reset_parse(void)
{
	static const char *const bad[] = {
		"", "{", "{\"result\":\"ok\"", "{\"result\":\"ok\",\"step\":\"os-commit\",\"started\":12,\"at\":",
		"{\"result\":\"ok\",\"step\":\"os-commit\",\"started\":12,\"at\":30",       /* cut short */
		"{\"result\":\"ok\",\"step\":\"os-commit\",\"started\":12,\"at\":-30}\n",   /* negative */
		"{\"result\":\"ok\",\"step\":\"os-commit\",\"started\":12,\"at\":30.5}\n",  /* fractional */
		"{\"result\":\"ok\",\"step\":\"os-commit\",\"started\":1e2,\"at\":30}\n",
		"{\"result\":\"ok\",\"step\":\"os-commit\",\"started\":-1,\"at\":30}\n",
		"{\"result\":\"ok\",\"step\":\"os-commit\",\"started\":1.5,\"at\":30}\n",
		"{\"result\":\"ok\",\"step\":\"Os-Commit\",\"started\":12,\"at\":30}\n",       /* uppercase */
		"{\"result\":\"ok\",\"step\":\"os\\\"commit\",\"started\":12,\"at\":30}\n",       /* a quote */
		"{\"result\":\"ok\",\"step\":\"os commit\",\"started\":12,\"at\":30}\n",
		"{\"result\":\"ok\",\"step\":\"os-commit\",\"started\":12,\"at\":12345678901}\n",   /* 11 digits */
		"{\"result\":\"ok\",\"step\":\"os-commit\",\"started\":12345678901,\"at\":30}\n",  /* 11 digits */
		"{\"result\":\"done\",\"step\":\"os-commit\",\"started\":12,\"at\":30}\n",   /* unknown result */
		"{\"result\":\"OK\",\"step\":\"os-commit\",\"started\":12,\"at\":30}\n",
		"{\"result\":\"ok\",\"step\":\"os-commit\",\"at\":30}\n",                    /* no started */
		"{\"result\":\"ok\",\"started\":12,\"at\":30}\n",                            /* no step */
		"{\"step\":\"os-commit\",\"started\":12,\"at\":30}\n",                       /* no result */
		"{\"result\":\"ok\",\"step\":\"\",\"started\":12,\"at\":30}\n",             /* empty step */
		"{\"result\":\"ok\",\"step\":\"os-commit\",\"started\":12,\"at\":30}\nx",   /* trailing text */
		"{\"result\":\"ok\",\"step\":\"os-commit\",\"started\":12,\"at\":30} ",
		"{\"result\":\"ok\",\"step\":\"abcdefghijklmnopqrstuvwxyz\",\"started\":12,\"at\":30}\n",
	};
	struct web_reset_view v;
	size_t i;

	for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
		memset(&v, 0, sizeof(v));
		v.no_password = true;
		CHECK(!web_reset_parse(bad[i], &v));
		CHECK(v.result == WRR_NONE);
		CHECK(v.no_password);           /* not this function's */
	}
	/* What web-reset writes: running at the start, then the final record with the same "started" */
	memset(&v, 0, sizeof(v));
	CHECK(web_reset_parse("{\"result\":\"running\",\"step\":\"start\",\"started\":812,\"at\":812}\n", &v));
	CHECK(v.result == WRR_RUNNING && v.started == 812 && v.at == 812);
	CHECK_STR(v.step, "start");
	CHECK(web_reset_parse("{\"result\":\"failed\",\"step\":\"restart-kvmd\",\"started\":812,\"at\":833}\n", &v));
	CHECK(v.result == WRR_FAILED && v.started == 812 && v.at == 833);
	CHECK_STR(v.step, "restart-kvmd");
	CHECK(web_reset_parse("{\"result\":\"ok\",\"step\":\"os-commit\",\"started\":0,\"at\":4294967295}", &v));
	CHECK(v.result == WRR_OK && v.started == 0 && v.at == 4294967295.0);
	/* ten digits are the limit */
	CHECK(web_reset_parse("{\"result\":\"ok\",\"step\":\"os-commit\",\"started\":9999999999,\"at\":9999999999}\n", &v));
	CHECK(v.started == 9999999999.0 && v.at == 9999999999.0);
	/* the end of a killed run keeps the start */
	CHECK(web_reset_parse("{\"result\":\"failed\",\"step\":\"killed\",\"started\":812,\"at\":1140}\n", &v));
	CHECK(web_reset_end_of(v.step) == WR_FAILED);
}

/* A hold while a run is already going joins it: no record of ours ever appears, and its end after the hold counts. */
static void test_web_reset_joined_run(void)
{
	struct web_reset w = { 0 };
	struct web_reset_view v;

	web_reset_press(&w);
	web_reset_launch(&w, 1000.5, true);
	/* The older run is still going: its running record, started long before, is read after the hold */
	v = wrv(WRR_RUNNING, 940);
	web_reset_poll(&w, &v, 1002);
	CHECK(w.state == WR_WORKING);
	/* It ends after the hold. Not at once: a run of our own might still write its record over this one */
	v = wrv(WRR_OK, 940);
	v.at = 1003;
	web_reset_poll(&w, &v, 1003);
	CHECK(w.state == WR_WORKING);
	web_reset_poll(&w, &v, 1000.5 + WEB_RESET_JOIN_S);
	CHECK(w.state == WR_DONE);
	/* Its failure is read by step as any */
	web_reset_ack(&w);
	web_reset_press(&w);
	web_reset_launch(&w, 2000.5, true);
	v = wrv(WRR_RUNNING, 1950);
	web_reset_poll(&w, &v, 2001);
	v = wrv(WRR_FAILED, 1950);
	v.at = 2020;
	snprintf(v.step, sizeof(v.step), "totp");
	web_reset_poll(&w, &v, 2021);
	CHECK(w.state == WR_UNCHANGED);
	/* An old run that ended in the hold's second, and no foreign running record seen after the hold: not ours, however
	 * long our own record takes (the script writes it at once, but a slow start must not be mistaken) */
	memset(&w, 0, sizeof(w));
	web_reset_press(&w);
	web_reset_launch(&w, 2500.5, true);
	v = wrv(WRR_OK, 2400);
	v.at = 2500;
	web_reset_poll(&w, &v, 2501);
	web_reset_poll(&w, &v, 2510);
	CHECK(w.state == WR_WORKING);
	/* then our own record arrives and ends */
	v = wrv(WRR_RUNNING, 2511);
	web_reset_poll(&w, &v, 2512);
	v = wrv(WRR_OK, 2511);
	v.at = 2530;
	web_reset_poll(&w, &v, 2531);
	CHECK(w.state == WR_DONE);
	/* Or nothing ever comes: the give-up ends it */
	memset(&w, 0, sizeof(w));
	web_reset_press(&w);
	web_reset_launch(&w, 2600.5, true);
	v = wrv(WRR_OK, 2400);
	v.at = 2600;
	web_reset_poll(&w, &v, 2600.5 + WEB_RESET_GIVE_UP_S + 1);
	CHECK(w.state == WR_FAILED);
	/* An end from before the hold is never taken, even with a foreign run seen */
	memset(&w, 0, sizeof(w));
	web_reset_press(&w);
	web_reset_launch(&w, 3000.5, true);
	v = wrv(WRR_RUNNING, 2900);
	web_reset_poll(&w, &v, 3001);
	v = wrv(WRR_OK, 2900);
	v.at = 2999;
	web_reset_poll(&w, &v, 3100);
	CHECK(w.state == WR_WORKING);
	/* Once a record of our own was seen, an older one does not count (it cannot come back, but must not decide) */
	memset(&w, 0, sizeof(w));
	web_reset_press(&w);
	web_reset_launch(&w, 4000.5, true);
	v = wrv(WRR_RUNNING, 4001);
	web_reset_poll(&w, &v, 4002);
	v = wrv(WRR_OK, 3900);
	v.at = 4010;
	web_reset_poll(&w, &v, 4020);
	CHECK(w.state == WR_WORKING);
}

static void test_web_reset_give_up(void)
{
	struct web_reset w = { 0 };
	struct web_reset_view v = wrv(WRR_RUNNING, 100);

	web_reset_press(&w);
	web_reset_launch(&w, 100, true);
	web_reset_poll(&w, &v, 100 + WEB_RESET_GIVE_UP_S);
	CHECK(w.state == WR_WORKING);
	web_reset_poll(&w, &v, 100 + WEB_RESET_GIVE_UP_S + 1);
	CHECK(w.state == WR_FAILED);
	CHECK(WEB_RESET_GIVE_UP_S > 300);       /* the unit's own timeout (5 min) comes first */

	/* No status file at all for as long: failed too */
	web_reset_ack(&w);
	web_reset_press(&w);
	web_reset_launch(&w, 1000, true);
	v = wrv(WRR_NONE, 0);
	web_reset_poll(&w, &v, 1000 + WEB_RESET_GIVE_UP_S + 1);
	CHECK(w.state == WR_FAILED);

	/* A result that comes in the same second as the limit wins over the clock */
	web_reset_ack(&w);
	web_reset_press(&w);
	web_reset_launch(&w, 2000, true);
	v = wrv(WRR_OK, 2300);
	web_reset_poll(&w, &v, 2000 + WEB_RESET_GIVE_UP_S + 5);
	CHECK(w.state == WR_DONE);

	/* The start command failed (sudo refused): nothing changed, without waiting */
	web_reset_ack(&w);
	web_reset_press(&w);
	web_reset_launch(&w, 3000, false);
	CHECK(w.state == WR_UNCHANGED);
	/* Poll and launch do nothing outside their state */
	v = wrv(WRR_OK, 3001);
	web_reset_poll(&w, &v, 3002);
	CHECK(w.state == WR_UNCHANGED);
	web_reset_ack(&w);
	web_reset_launch(&w, 3100, true);
	CHECK(w.state == WR_IDLE);
}

/* The reset that never restarts: "Erasing" for a minute at most. */
static void test_reset_gave_up(void)
{
	CHECK(!reset_gave_up(0));
	CHECK(!reset_gave_up(RESET_GIVE_UP_MS - 1));
	CHECK(reset_gave_up(RESET_GIVE_UP_MS));
	CHECK(reset_gave_up(RESET_GIVE_UP_MS * 10));
	CHECK(RESET_GIVE_UP_MS == 60000);
	CHECK(reset_incomplete_due(true, 0));
	CHECK(reset_incomplete_due(true, RESET_INCOMPLETE_MS - 1));
	CHECK(!reset_incomplete_due(true, RESET_INCOMPLETE_MS));
	CHECK(!reset_incomplete_due(false, 0));
}

/* The Access screen's virtual media row: which line it shows, when it can change, and what counts as on. */
static void test_media_row(void)
{
	/* known, busy, failed, on, pin */
	CHECK(media_line(false, false, false, true, true) == MEDIA_LINE_UNKNOWN);
	CHECK(media_line(false, true, true, true, true) == MEDIA_LINE_UNKNOWN);
	CHECK(media_line(true, true, false, true, true) == MEDIA_LINE_CHANGING);
	CHECK(media_line(true, true, true, false, false) == MEDIA_LINE_CHANGING);
	CHECK(media_line(true, false, true, true, true) == MEDIA_LINE_FAILED);
	CHECK(media_line(true, false, true, false, false) == MEDIA_LINE_FAILED);
	CHECK(media_line(true, false, false, true, false) == MEDIA_LINE_NO_PIN);
	CHECK(media_line(true, false, false, false, false) == MEDIA_LINE_NO_PIN);
	CHECK(media_line(true, false, false, true, true) == MEDIA_LINE_ON);
	CHECK(media_line(true, false, false, false, true) == MEDIA_LINE_OFF);

	CHECK(media_can_change(true, false, true));
	CHECK(!media_can_change(false, false, true));
	CHECK(!media_can_change(true, true, true));
	CHECK(!media_can_change(true, false, false));

	CHECK(media_is_on(true, -1) && !media_is_on(false, -1));  /* no gadget to ask: the saved switch */
	CHECK(media_is_on(false, 1));   /* the gadget still has the drive: on, whatever the switch says */
	CHECK(!media_is_on(true, 0));   /* the gadget has none: off */

	/* failed, known, on, asked_on: the failure stays until the state read matches the request */
	CHECK(media_failed_after_poll(true, true, true, false));
	CHECK(!media_failed_after_poll(true, true, false, false));
	CHECK(media_failed_after_poll(true, false, false, false));
	CHECK(!media_failed_after_poll(false, true, true, false));
}

static void test_settings(void)
{
	char path[] = "/tmp/rm10-screen-test-XXXXXX";
	struct settings s = { .lang = LANG_PT, .brightness = 35, .sleep_s = 0 };
	int fd = mkstemp(path);
	FILE *f;

	CHECK(fd >= 0);
	close(fd);
	CHECK(settings_save(path, &s));
	s.lang = LANG_EN;
	s.brightness = 1;
	s.sleep_s = 1;
	settings_load(path, &s);
	CHECK(s.lang == LANG_PT && s.brightness == 35 && s.sleep_s == 0);
	/* Values out of range, or a sleep time the screen does not offer, get the defaults. */
	f = fopen(path, "w");
	CHECK(f != NULL);
	fputs("brightness=2\nsleep=45\n", f);
	fclose(f);
	settings_load(path, &s);
	CHECK(s.brightness == BRIGHTNESS_DEFAULT && s.sleep_s == SLEEP_DEFAULT);
	f = fopen(path, "w");
	fputs("brightness=70x\nsleep=300\n", f);
	fclose(f);
	settings_load(path, &s);
	CHECK(s.brightness == BRIGHTNESS_DEFAULT && s.sleep_s == 300);
	/* The PIN: kept as salt and hash, checked, cleared; a broken line is no PIN. */
	CHECK(!settings_set_pin(&s, "12"));
	CHECK(settings_set_pin(&s, "4821") && settings_has_pin(&s) && !strstr(s.pin, "4821"));
	CHECK(settings_save(path, &s));
	{
		struct stat sb;

		CHECK(stat(path, &sb) == 0 && (sb.st_mode & 0777) == 0600);
	}
	settings_load(path, &s);
	CHECK(settings_pin_ok(&s, "4821") && !settings_pin_ok(&s, "4822") && !settings_pin_ok(&s, "482"));
	{
		struct settings t = s;

		CHECK(settings_set_pin(&t, "4821") && strcmp(t.pin, s.pin) != 0);  /* a new salt each time */
		t.pin[5] = 'z';
		CHECK(!settings_has_pin(&t) && !settings_pin_ok(&t, "4821"));
	}
	CHECK(settings_set_pin(&s, NULL) && !settings_has_pin(&s));
	unlink(path);
	/* A missing file gives the defaults. */
	settings_load(path, &s);
	CHECK(s.lang == LANG_EN && s.brightness == BRIGHTNESS_DEFAULT && s.sleep_s == SLEEP_DEFAULT && !s.pin[0]);
}

static void test_lockout(void)
{
	char path[] = "/tmp/rm10-screen-lockout-XXXXXX";
	struct lockout l = { .wrong = 3, .waits = 2, .pending = 1 }, r;
	struct stat sb;
	char tmp[64];
	int fd = mkstemp(path);
	FILE *f;

	CHECK(fd >= 0);
	close(fd);
	/* The waits: 30 s, doubling, up to 16 min. */
	CHECK(lockout_wait_ms(0) == 30000 && lockout_wait_ms(1) == 60000 && lockout_wait_ms(4) == 480000);
	CHECK(lockout_wait_ms(5) == LOCKOUT_WAIT_MAX_MS && lockout_wait_ms(900) == LOCKOUT_WAIT_MAX_MS);
	CHECK(lockout_wait_ms(-1) == 30000);
	/* What was saved comes back after a restart, readable by the screen's user only. */
	CHECK(lockout_save(path, &l));
	CHECK(stat(path, &sb) == 0 && (sb.st_mode & 0777) == 0600);
	snprintf(tmp, sizeof(tmp), "%s.new", path);
	CHECK(stat(tmp, &sb) != 0);  /* no temporary file left */
	lockout_load(path, &r);
	CHECK(r.wrong == 3 && r.waits == 2 && r.pending == 1);
	/* Nothing to keep removes the file; a missing file is no failures. */
	l.wrong = 0;
	l.waits = 0;
	l.pending = 0;
	CHECK(lockout_save(path, &l));
	CHECK(stat(path, &sb) != 0);
	CHECK(lockout_save(path, &l));
	r.wrong = 9;
	r.waits = 9;
	lockout_load(path, &r);
	CHECK(r.wrong == 0 && r.waits == 0);
	/* A number out of range saturates, so a big value is no way to a small one; what is no number is 0. */
	f = fopen(path, "w");
	CHECK(f != NULL);
	fputs("wrong=7\nwaits=5000\npending=9\n", f);
	fclose(f);
	lockout_load(path, &r);
	CHECK(r.wrong == LOCKOUT_TRIES - 1 && r.waits == LOCKOUT_WAITS_MAX && r.pending == 1);
	f = fopen(path, "w");
	fputs("wrong=-3\nwaits=x\n", f);
	fclose(f);
	lockout_load(path, &r);
	CHECK(r.wrong == 0 && r.waits == 0 && r.pending == 0);
	/* A wait served before the restart is kept as served. */
	l.waits = 3;
	CHECK(lockout_save(path, &l) && stat(path, &sb) == 0);
	lockout_load(path, &r);
	CHECK(r.waits == 3 && r.pending == 0);
	unlink(path);
}

static void test_blank(void)
{
	static uint32_t px[32 * 18];
	struct blank b = { 0 };
	int mean, peak, i;

	/* Three black samples in a row; a bright one undoes it at once. */
	CHECK(!blank_sample(&b, 16, 30));
	CHECK(!blank_sample(&b, 16, 30));
	CHECK(blank_sample(&b, 16, 30));
	CHECK(blank_sample(&b, 0, 0));
	CHECK(!blank_sample(&b, 16, 200));   /* a cursor on black */
	CHECK(!blank_sample(&b, 10, 10));
	/* Luma: black, then one white pixel on the grid. */
	for (i = 0; i < 32 * 18; i++)
		px[i] = 0xFF101010;
	picture_luma(px, 32, 18, 4, &mean, &peak);
	CHECK(mean == 16 && peak == 16);
	px[2 * 32 + 2] = 0xFFFFFFFF;
	picture_luma(px, 32, 18, 4, &mean, &peak);
	CHECK(peak == 255 && mean == (31 * 16 + 255) / 32);   /* 4 x 8 samples */
}

static void test_wifi_qr(void)
{
	char buf[128];

	wifi_qr_text(buf, sizeof(buf), "RACKSIDE-3C5A", "k7m2-q9xf-h3pd");
	CHECK_STR(buf, "WIFI:T:WPA;S:RACKSIDE-3C5A;P:k7m2-q9xf-h3pd;;");
	wifi_qr_text(buf, sizeof(buf), "a;b:c", "p\"w\\,");
	CHECK_STR(buf, "WIFI:T:WPA;S:a\\;b\\:c;P:p\\\"w\\\\\\,;;");
	wifi_qr_text(buf, 20, "RACKSIDE-3C5A", "k7m2-q9xf-h3pd");
	CHECK(strlen(buf) < 20);
}

static void test_zones(void)
{
	char buf[64];

	format_utc_offset(buf, sizeof(buf), 0);
	CHECK_STR(buf, "UTC");
	format_utc_offset(buf, sizeof(buf), -180);
	CHECK_STR(buf, "UTC\u22123");
	format_utc_offset(buf, sizeof(buf), 330);
	CHECK_STR(buf, "UTC+5:30");
	format_utc_offset(buf, sizeof(buf), -570);
	CHECK_STR(buf, "UTC\u22129:30");
	format_zone(buf, sizeof(buf), "America/Sao_Paulo", 0);
	CHECK_STR(buf, "America/Sao Paulo");
	format_zone(buf, sizeof(buf), "America/Sao_Paulo", 1);
	CHECK_STR(buf, "Sao Paulo");
	format_zone(buf, sizeof(buf), "America/Argentina/Buenos_Aires", 1);
	CHECK_STR(buf, "Argentina/Buenos Aires");
	format_zone(buf, sizeof(buf), "UTC", 1);
	CHECK_STR(buf, "UTC");
	format_zone(buf, 6, "America/Sao_Paulo", 1);
	CHECK_STR(buf, "Sao P");
}

static void test_update_status(void)
{
	struct update_view u = { 0 };

	CHECK(update_status(&u) == UPS_UNKNOWN);
	CHECK(!update_busy(&u));
	u.known = true;
	strcpy(u.job, "idle");
	strcpy(u.current, "0.2.0");
	CHECK(update_status(&u) == UPS_CURRENT);
	CHECK(!update_pending(&u));
	CHECK(!update_busy(&u));
	strcpy(u.available, "0.3.0");
	CHECK(update_status(&u) == UPS_NO_IMAGE);   /* a tag with no image yet: nothing to install */
	CHECK(!update_pending(&u));
	u.avail_image = true;
	CHECK(update_status(&u) == UPS_AVAILABLE);
	CHECK(update_pending(&u));
	u.checking = true;
	CHECK(update_status(&u) == UPS_CHECKING);
	CHECK(update_busy(&u));
	u.checking = false;
	u.check_failed = u.needs_token = true;
	CHECK(update_status(&u) == UPS_TOKEN);       /* the reason that has a fix comes first */
	u.needs_token = false;
	CHECK(update_status(&u) == UPS_CHECK_FAILED);
	/* What is happening wins over the last check. */
	strcpy(u.job, "downloading");
	CHECK(update_status(&u) == UPS_DOWNLOADING);
	CHECK(update_busy(&u));
	strcpy(u.job, "verifying");
	CHECK(update_status(&u) == UPS_VERIFYING);
	CHECK(update_busy(&u));
	strcpy(u.job, "approving");                  /* the screen's own install, waiting for its code */
	CHECK(update_status(&u) == UPS_VERIFYING);
	CHECK(update_busy(&u));
	strcpy(u.job, "ready");
	u.job_release = true;
	CHECK(update_status(&u) == UPS_UNSIGNED);
	u.job_release = false;                       /* a file sent on the web is not the screen's to install */
	CHECK(update_status(&u) == UPS_CHECK_FAILED);
	strcpy(u.job, "installing");
	CHECK(update_status(&u) == UPS_RESTARTING);
	CHECK(update_busy(&u));
	strcpy(u.job, "restarting");
	CHECK(update_status(&u) == UPS_RESTARTING);
	strcpy(u.job, "installed");
	CHECK(update_status(&u) == UPS_INSTALLED);
	CHECK(!update_busy(&u));
	strcpy(u.job, "error");
	CHECK(update_status(&u) == UPS_FAILED);
}

/* ---- the preview file the streamer writes ---- */

#define PV_W 8
#define PV_H 4
#define PV_BYTES (PVSHM_HEADER + PV_W * PV_H * 4)

/* What the streamer does for a frame: odd seq, the pixels, even seq. */
static void pv_write(uint8_t *map, uint32_t seq, uint32_t value, uint64_t ts)
{
	struct pvshm_header *hd = (struct pvshm_header *)map;
	uint32_t *px = (uint32_t *)(map + PVSHM_HEADER);
	int i;

	__atomic_store_n(&hd->seq, seq - 1, __ATOMIC_RELAXED);
	__atomic_thread_fence(__ATOMIC_RELEASE);
	for (i = 0; i < PV_W * PV_H; i++)
		px[i] = value;
	hd->frame_ts = ts;
	__atomic_store_n(&hd->seq, seq, __ATOMIC_RELEASE);
}

static void pv_init(uint8_t *map)
{
	struct pvshm_header *hd = (struct pvshm_header *)map;

	memset(map, 0, PV_BYTES);
	memcpy(hd->magic, PVSHM_MAGIC, 8);
	hd->version = PVSHM_VERSION;
	hd->header_size = PVSHM_HEADER;
	hd->width = PV_W;
	hd->height = PV_H;
}

struct pv_writer {
	uint8_t *map;
	volatile int stop;
};

static void *pv_writer(void *arg)
{
	struct pv_writer *w = arg;
	uint32_t seq = 2, value = 1;

	while (!w->stop) {
		pv_write(w->map, seq, value, 1000);
		seq += 2;
		value += 0x010101;
	}
	return NULL;
}

/* The streamer starts the next frame while the copy runs: the seq read after the copy tells. */
static int pv_hook_calls;

static void pv_tear_always(void *map)
{
	pv_hook_calls++;
	((struct pvshm_header *)map)->seq += 2;
}

static void pv_tear_once(void *map)
{
	if (!pv_hook_calls++)
		((struct pvshm_header *)map)->seq += 2;
}

static void test_pvshm_same_file(void)
{
	struct stat a = { .st_dev = 7, .st_ino = 100 }, b = a;

	CHECK(pvshm_same_file(&a, &b));
	b.st_ino = 101;                                 /* the streamer started again: another file */
	CHECK(!pvshm_same_file(&a, &b));
	b = a;
	b.st_dev = 8;
	CHECK(!pvshm_same_file(&a, &b));
}

static void test_pv_step(void)
{
	/* A new frame: show it, nothing else */
	CHECK(pv_step(10000, true, true, 9900, 9000) == PV_PUBLISH);
	/* Quiet for less than 2 s: wait */
	CHECK(pv_step(10000, true, false, 8500, 8000) == 0);
	/* 2 s with no new frame since the last frame: map the file again */
	CHECK(pv_step(10000, true, false, 8000, 7000) == PV_REOPEN);
	/* Mapped a moment ago: the 2 s count from then */
	CHECK(pv_step(10000, true, false, 6000, 9500) == 0);
	CHECK(pv_step(11500, true, false, 5000, 9500) == (PV_REOPEN | PV_FALLBACK));
	/* No file: nothing to reopen, the fallback after 5 s */
	CHECK(pv_step(10000, false, false, 6000, 0) == 0);
	CHECK(pv_step(11000, false, false, 6000, 0) == PV_FALLBACK);
	/* A frame showing at the 5 s mark is not a reason for the fallback */
	CHECK(pv_step(11000, true, true, 6000, 0) == PV_PUBLISH);
	/* The session begins: last_new is its start, so the first 5 s wait for the streamer */
	CHECK(pv_step(1004, false, false, 1000, 0) == 0);
	CHECK(pv_step(6000, false, false, 1000, 0) == PV_FALLBACK);
}

static void test_pvshm_file(void)
{
	struct stat st = { .st_mode = S_IFREG | 0640, .st_nlink = 1, .st_uid = 996, .st_size = 1000 };

	CHECK(pvshm_file_ok(&st, 996, 1000));
	CHECK(!pvshm_file_ok(&st, 996, 1001));          /* too short: the mapping would fault */
	CHECK(!pvshm_file_ok(&st, 1000, 1000));         /* someone else's file */
	st.st_nlink = 2;
	CHECK(!pvshm_file_ok(&st, 996, 1000));          /* a hard link */
	st.st_nlink = 1;
	st.st_mode = S_IFLNK | 0777;
	CHECK(!pvshm_file_ok(&st, 996, 1000));
	st.st_mode = S_IFDIR | 0755;
	CHECK(!pvshm_file_ok(&st, 996, 1000));
	st.st_mode = S_IFREG | 0666;                    /* one others can write is not used */
	CHECK(!pvshm_file_ok(&st, 996, 1000));
	st.st_mode = S_IFREG | 0660;
	CHECK(!pvshm_file_ok(&st, 996, 1000));
	st.st_mode = S_IFREG | 0604;
	CHECK(pvshm_file_ok(&st, 996, 1000));
	st.st_mode = S_IFREG | 0640;
	CHECK(pvshm_file_ok(&st, 996, 1000));
}

static void test_pvshm(void)
{
	static _Alignas(8) uint8_t map[PV_BYTES];
	uint32_t got[PV_W * PV_H], seq = 0;
	bool online = true;
	struct pv_writer w = { .map = map };
	pthread_t t;
	int i, seen = 0, torn = 0;

	pv_init(map);
	CHECK(pvshm_valid(map, sizeof(map), PV_W, PV_H));
	CHECK(!pvshm_valid(map, sizeof(map), PV_W, PV_H + 1));          /* another size than ours */
	CHECK(!pvshm_valid(map, sizeof(map) - 4, PV_W, PV_H));          /* a file too short */
	CHECK(!pvshm_valid(map, 10, PV_W, PV_H));
	CHECK(!pvshm_valid(NULL, 0, PV_W, PV_H));
	map[0] = 'X';
	CHECK(!pvshm_valid(map, sizeof(map), PV_W, PV_H));              /* not our magic */
	map[0] = 'R';
	((struct pvshm_header *)map)->version = 2;
	CHECK(!pvshm_valid(map, sizeof(map), PV_W, PV_H));
	((struct pvshm_header *)map)->version = PVSHM_VERSION;

	CHECK(!pvshm_read(map, PV_W, PV_H, got, 0, &seq, &online));     /* seq 0: no frame yet */

	
	pv_write(map, 2, 0xFF102030u, 500);
	CHECK(pvshm_read(map, PV_W, PV_H, got, 0, &seq, &online));
	CHECK(seq == 2 && got[0] == 0xFF102030u && got[PV_W * PV_H - 1] == 0xFF102030u && !online);
	CHECK(!pvshm_read(map, PV_W, PV_H, got, 501, &seq, &online));   /* made before the session began */
	CHECK(pvshm_read(map, PV_W, PV_H, got, 500, &seq, &online));
	CHECK(!pvshm_read(map, PV_W + 1, PV_H, got, 0, &seq, &online)); /* never reads another size */

	((struct pvshm_header *)map)->seq = 5;                          /* being written */
	CHECK(!pvshm_read(map, PV_W, PV_H, got, 0, &seq, &online));
	((struct pvshm_header *)map)->online = 1;
	((struct pvshm_header *)map)->seq = 6;
	CHECK(pvshm_read(map, PV_W, PV_H, got, 0, &seq, &online) && online);

	/* The second read of seq: a frame the streamer began to rewrite during the copy is not taken */
	pv_write(map, 8, 0xFF0000FFu, 500);
	pv_hook_calls = 0;
	pvshm_between_hook = pv_tear_always;
	CHECK(!pvshm_read(map, PV_W, PV_H, got, 0, &seq, &online));
	CHECK(pv_hook_calls == 4);                                      /* tried again, then gave up */
	pv_write(map, 8, 0xFF0000FFu, 500);
	pv_hook_calls = 0;
	pvshm_between_hook = pv_tear_once;
	CHECK(pvshm_read(map, PV_W, PV_H, got, 0, &seq, &online));      /* the second try is whole */
	CHECK(pv_hook_calls == 2 && seq == 10);
	pvshm_between_hook = NULL;
	CHECK(pvshm_seq_begin(map) == 10);
	((struct pvshm_header *)map)->seq = 11;
	CHECK(pvshm_seq_begin(map) == 0);
	((struct pvshm_header *)map)->seq = 10;

	/* The streamer on the other thread, all the time: every frame taken is of one value only (a smoke test:
	 * the deterministic ones are above). */
	pthread_create(&t, NULL, pv_writer, &w);
	for (i = 0; i < 200000; i++) {
		int k;

		if (!pvshm_read(map, PV_W, PV_H, got, 0, &seq, &online))
			continue;
		seen++;
		for (k = 1; k < PV_W * PV_H; k++)
			if (got[k] != got[0])
				torn++;
	}
	w.stop = 1;
	pthread_join(t, NULL);
	CHECK(seen > 0);
	CHECK(torn == 0);
}

static void test_http_status(void)
{
	/* Not NUL-terminated: the buffer holds exactly the bytes read, with other bytes right after it. */
	static const unsigned char ok[] = "HTTP/1.0 200 OKXXXX";
	static const unsigned char noreply[] = "HTTP/1.0 404";

	CHECK(http_status_line(ok, 15) == 200);
	CHECK(http_status_line((const unsigned char *)"HTTP/1.1 503 Busy\r\n", 19) == 503);
	CHECK(http_status_line(noreply, 12) == 404);
	CHECK(http_status_line(noreply, 11) == -1);  /* The last digit is not there */
	CHECK(http_status_line(ok, 0) == -1);
	CHECK(http_status_line(ok, 8) == -1);
	CHECK(http_status_line((const unsigned char *)"HTTP/1.0 2000 X", 15) == -1);
	CHECK(http_status_line((const unsigned char *)"HTTP/1.0 20x OK", 15) == -1);
	CHECK(http_status_line((const unsigned char *)"HTTP/1.0 -20 OK", 15) == -1);
	CHECK(http_status_line((const unsigned char *)"HTTP/1.0  200 OK", 16) == -1);
	CHECK(http_status_line((const unsigned char *)"\xff\xd8\xff\xe0 JFIF 200", 15) == -1);  /* A JPEG */
	CHECK(http_status_line((const unsigned char *)"XTTP/1.0 200 OK", 15) == -1);
}

static void test_hdr_badge(void)
{
	struct hdr_badge b = { 0 };

	CHECK(color_parse("bt2020\n") == COLOR_BT2020);
	CHECK(color_parse("bt2020") == COLOR_BT2020);
	CHECK(color_parse("bt709\n") == COLOR_BT709);
	CHECK(color_parse("bt601\n") == COLOR_BT601);
	CHECK(color_parse("srgb\n") == COLOR_SRGB);
	CHECK(color_parse("unknown\n") == COLOR_UNKNOWN);
	CHECK(color_parse("") == COLOR_UNKNOWN && color_parse(NULL) == COLOR_UNKNOWN);
	CHECK(color_parse("bt2020x") == COLOR_UNKNOWN && color_parse("BT2020") == COLOR_UNKNOWN);

	/* Only bt2020 lights it, and a known other word turns it off at once. */
	CHECK(!hdr_badge_update(&b, COLOR_BT709, 1000));
	CHECK(hdr_badge_update(&b, COLOR_BT2020, 2000));
	CHECK(!hdr_badge_update(&b, COLOR_BT601, 3000));
	CHECK(hdr_badge_update(&b, COLOR_BT2020, 4000));
	CHECK(!hdr_badge_update(&b, COLOR_SRGB, 5000));

	/* A relock: unknown for a while, then the word comes back; the badge stays through it. */
	CHECK(hdr_badge_update(&b, COLOR_BT2020, 10000));
	CHECK(hdr_badge_update(&b, COLOR_UNKNOWN, 11000));
	CHECK(hdr_badge_update(&b, COLOR_UNKNOWN, 12999));
	CHECK(hdr_badge_update(&b, COLOR_BT2020, 13000));
	CHECK(hdr_badge_update(&b, COLOR_UNKNOWN, 14000));  /* the 3 s count starts again at each unknown */
	CHECK(hdr_badge_update(&b, COLOR_UNKNOWN, 16999));
	/* ... and out after 3 s of unknown */
	CHECK(!hdr_badge_update(&b, COLOR_UNKNOWN, 17000));
	CHECK(!hdr_badge_update(&b, COLOR_UNKNOWN, 17500));
	/* unknown never lights it */
	CHECK(!hdr_badge_update(&b, COLOR_UNKNOWN, 18000));
	/* The relock that comes back as another word: off at once */
	CHECK(hdr_badge_update(&b, COLOR_BT2020, 20000));
	CHECK(hdr_badge_update(&b, COLOR_UNKNOWN, 21000));
	CHECK(!hdr_badge_update(&b, COLOR_BT709, 22000));
	/* The tick wrapping around 2^32 ms does not change the count */
	CHECK(hdr_badge_update(&b, COLOR_BT2020, 0xFFFFFF00u));
	CHECK(hdr_badge_update(&b, COLOR_UNKNOWN, 0xFFFFFF10u));
	CHECK(hdr_badge_update(&b, COLOR_UNKNOWN, 0xFFFFFF10u + 2900));
	CHECK(!hdr_badge_update(&b, COLOR_UNKNOWN, 0xFFFFFF10u + 3000));
}

/* The web request screen: what the file may hold, what shows and when. */
static struct web_fields ssh_fields(void)
{
	struct web_fields f = {
		.kind = "ssh-key", .id = "0123456789abcdef", .code = "527064",
		.fingerprint = "SHA256:7nC2Qk3xAbCdEfGhIjKlMnOpQrStUvWxYz0123456pQ", .comment = "laptop@home.lan",
		.has_expires = true, .expires_at = 1000.5,
	};

	return f;
}

static struct web_fields install_fields(void)
{
	struct web_fields f = {
		.kind = "install", .id = "fedcba9876543210", .code = "000123",
		.sha256 = "9f2c1b7a3d4e5f609f2c1b7a3d4e5f609f2c1b7a3d4e5f609f2c1b7a3d4e5f60",
		.has_size = true, .size = 54700000, .has_expires = true, .expires_at = 77,
	};

	return f;
}

static void test_web_parse(void)
{
	struct web_request r, keep;
	struct web_fields f;
	const struct web_fields ok_ssh = ssh_fields(), ok_inst = install_fields();

	CHECK(web_request_parse(&ok_ssh, &r));
	CHECK(r.kind == WEB_SSH_KEY);
	CHECK_STR(r.code, "527064");
	CHECK_STR(r.comment, "laptop@home.lan");
	CHECK(r.expires_at == 1000.5);
	CHECK(web_request_parse(&ok_inst, &r));
	CHECK(r.kind == WEB_INSTALL && r.size == 54700000);
	CHECK_STR(r.id, "fedcba9876543210");
	/* A key without a comment is fine, and the install's key fields are not needed. */
	f = ok_ssh;
	f.comment = "";
	CHECK(web_request_parse(&f, &r));
	f.comment = NULL;
	CHECK(!web_request_parse(&f, &r));

	memset(&keep, 0, sizeof(keep));
	keep.size = 42;
	r = keep;
#define BAD(field, value)                                                  \
	do {                                                               \
		struct web_fields g = ok_ssh;                              \
		g.field = value;                                           \
		CHECK(!web_request_parse(&g, &r));                         \
		CHECK(r.size == 42 && r.kind == WEB_NONE);                 \
	} while (0)
	BAD(kind, NULL);
	BAD(kind, "");
	BAD(kind, "ssh");
	BAD(kind, "SSH-KEY");
	BAD(id, NULL);
	BAD(id, "0123456789abcde");
	BAD(id, "0123456789abcdef0");
	BAD(id, "0123456789ABCDEF");
	BAD(id, "0123456789abcdeg");
	BAD(code, NULL);
	BAD(code, "52706");
	BAD(code, "5270640");
	BAD(code, "52706a");
	BAD(code, "527 064");
	BAD(code, "-27064");
	BAD(fingerprint, NULL);
	BAD(fingerprint, "SHA256:short");
	BAD(fingerprint, "MD5:7nC2Qk3xAbCdEfGhIjKlMnOpQrStUvWxYz0123456pQxx");
	BAD(fingerprint, "SHA256:7nC2Qk3xAbCdEfGhIjKlMnOpQrStUvWxYz0123456p-Q");
	BAD(fingerprint, "SHA256:7nC2Qk3xAbCdEfGhIjKlMnOpQrStUvWxYz0123456pQQ");
	BAD(comment, "semi;colon");
	BAD(comment, "quote\"");
	BAD(comment, "new\nline");
	BAD(comment, "caf\xc3\xa9");
	BAD(comment, "a+b");
	BAD(comment, "0123456789012345678901234567890123456789012345678901234567890123x");
	BAD(has_expires, false);
	BAD(expires_at, 0);
	BAD(expires_at, -5);
	BAD(expires_at, 1.0 / 0.0);
	BAD(expires_at, 0.0 / 0.0);
#undef BAD
	{
		/* 64 characters is the limit, and the limit is fine. */
		struct web_fields g = ok_ssh;

		g.comment = "0123456789012345678901234567890123456789012345678901234567890123";
		CHECK(web_request_parse(&g, &r));
	}
#define BAD_I(field, value)                                                \
	do {                                                               \
		struct web_fields g = ok_inst;                             \
		g.field = value;                                           \
		CHECK(!web_request_parse(&g, &r));                         \
	} while (0)
	BAD_I(sha256, NULL);
	BAD_I(sha256, "9f2c");
	BAD_I(sha256, "9F2C1B7A3D4E5F609F2C1B7A3D4E5F609F2C1B7A3D4E5F609F2C1B7A3D4E5F60");
	BAD_I(sha256, "9f2c1b7a3d4e5f609f2c1b7a3d4e5f609f2c1b7a3d4e5f609f2c1b7a3d4e5f6g");
	BAD_I(has_size, false);
	BAD_I(size, 0);
	BAD_I(size, -1);
	BAD_I(size, 1000000000000LL);
#undef BAD_I
}

static void test_web_format(void)
{
	char buf[128];
	struct web_fields f = ssh_fields();
	struct web_request r;

	format_code(buf, sizeof(buf), "527064");
	CHECK_STR(buf, "527 064");
	format_code(buf, sizeof(buf), "000123");
	CHECK_STR(buf, "000 123");
	format_left(buf, sizeof(buf), 300);
	CHECK_STR(buf, "5 min");
	format_left(buf, sizeof(buf), 299);
	CHECK_STR(buf, "5 min");
	format_left(buf, sizeof(buf), 61);
	CHECK_STR(buf, "2 min");
	format_left(buf, sizeof(buf), 60);
	CHECK_STR(buf, "1 min");
	format_left(buf, sizeof(buf), 59);
	CHECK_STR(buf, "59 s");
	format_left(buf, sizeof(buf), 1);
	CHECK_STR(buf, "1 s");
	format_left(buf, sizeof(buf), 0);
	CHECK_STR(buf, "0 s");
	format_left(buf, sizeof(buf), -4);
	CHECK_STR(buf, "0 s");

	CHECK(web_request_parse(&f, &r));
	web_subject(buf, sizeof(buf), &r);
	CHECK_STR(buf, "SHA256:7nC2Qk3x\u20263456pQ");
	web_comment(buf, sizeof(buf), &r);
	CHECK_STR(buf, "\"laptop@home.lan\"");
	f.comment = "";
	CHECK(web_request_parse(&f, &r));
	web_subject(buf, sizeof(buf), &r);
	CHECK_STR(buf, "SHA256:7nC2Qk3x\u20263456pQ");
	web_comment(buf, sizeof(buf), &r);
	CHECK_STR(buf, "");
	f = install_fields();
	CHECK(web_request_parse(&f, &r));
	/* The image: the hash on line 1, the size on line 2 where the key's comment goes (no quotes). */
	web_subject(buf, sizeof(buf), &r);
	CHECK_STR(buf, "sha256 9f2c1b7a3d4e5f60");
	web_comment(buf, sizeof(buf), &r);
	CHECK_STR(buf, "54.7 MB");
	f.size = 999;
	CHECK(web_request_parse(&f, &r));
	web_subject(buf, sizeof(buf), &r);
	CHECK_STR(buf, "sha256 9f2c1b7a3d4e5f60");
	web_comment(buf, sizeof(buf), &r);
	CHECK_STR(buf, "0.0 MB");
	/* Never overflows a small buffer. */
	web_subject(buf, 8, &r);
	CHECK(strlen(buf) < 8);
	web_comment(buf, 4, &r);
	CHECK(strlen(buf) < 4);
}

static void test_web_left(void)
{
	struct web_request r = { .kind = WEB_INSTALL, .expires_at = 1000 };

	CHECK(web_left(&r, 700) == 300);
	CHECK(web_left(&r, 700.4) == 300);
	CHECK(web_left(&r, 999.2) == 1);
	CHECK(web_left(&r, 1000) == 0);
	CHECK(web_left(&r, 1500) == 0);
	{
		double a = boot_seconds(), b = boot_seconds();

		CHECK(a > 0 && b >= a);
	}
}

static void test_web_view(void)
{
	struct web_fields f = ssh_fields();
	struct web_request r;

	f.expires_at = 1000;
	CHECK(web_request_parse(&f, &r));
	web_own_id_set("");
	/* now, locked, entering a PIN or password, refused id */
	CHECK(web_view_of(NULL, 0, false, false, NULL) == WEB_VIEW_NONE);
	CHECK(web_view_of(&r, 700, false, false, NULL) == WEB_VIEW_CODE);
	CHECK(web_view_of(&r, 700, false, false, "") == WEB_VIEW_CODE);
	CHECK(web_view_of(&r, 700, false, false, "ffffffffffffffff") == WEB_VIEW_CODE);
	/* Locked: only the note, whatever else. */
	CHECK(web_view_of(&r, 700, true, false, NULL) == WEB_VIEW_NOTE);
	CHECK(web_view_of(&r, 700, true, true, NULL) == WEB_VIEW_NOTE);
	/* A PIN or password being typed is not interrupted. */
	CHECK(web_view_of(&r, 700, false, true, NULL) == WEB_VIEW_WAIT);
	/* Expired: nothing, even while locked. */
	CHECK(web_view_of(&r, 1000, false, false, NULL) == WEB_VIEW_NONE);
	CHECK(web_view_of(&r, 1000, true, false, NULL) == WEB_VIEW_NONE);
	CHECK(web_view_of(&r, 5000, false, true, NULL) == WEB_VIEW_NONE);
	/* Refused on the screen. */
	CHECK(web_view_of(&r, 700, false, false, r.id) == WEB_VIEW_NONE);
	CHECK(web_view_of(&r, 700, true, false, r.id) == WEB_VIEW_NONE);
	/* The screen's own request is not a web request. */
	web_own_id_set(r.id);
	CHECK(web_is_own(r.id));
	CHECK(web_view_of(&r, 700, false, false, NULL) == WEB_VIEW_NONE);
	CHECK(web_view_of(&r, 700, true, false, NULL) == WEB_VIEW_NONE);
	web_own_id_set("0000000000000000");
	CHECK(!web_is_own(r.id));
	CHECK(web_view_of(&r, 700, false, false, NULL) == WEB_VIEW_CODE);
	web_own_id_set("");
	CHECK(!web_is_own(r.id) && !web_is_own(""));
	/* The screen's install was asked for and its id is not known yet: an install request is not shown, a key's is. */
	web_own_expect(900);
	{
		struct web_request key = r;

		key.kind = WEB_INSTALL;
		CHECK(web_view_of(&key, 700, false, false, NULL) == WEB_VIEW_NONE);
		CHECK(web_view_of(&key, 700, true, false, NULL) == WEB_VIEW_NONE);
		CHECK(web_view_of(&r, 700, false, false, NULL) == WEB_VIEW_CODE);   /* r is an SSH key */
		CHECK(web_view_of(&key, 900, false, false, NULL) == WEB_VIEW_CODE); /* the wait ran out */
		web_own_expect(0);
		CHECK(web_view_of(&key, 700, false, false, NULL) == WEB_VIEW_CODE);
	}
	/* Nothing to show for the empty kind. */
	memset(&r, 0, sizeof(r));
	CHECK(web_view_of(&r, 0, false, false, NULL) == WEB_VIEW_NONE);
}

static void test_web_later_and_awake(void)
{
	struct web_fields f = ssh_fields();
	struct web_request r;

	f.expires_at = 1000;
	CHECK(web_request_parse(&f, &r));
	/* Later hides the code of that id only; the lock's note and other requests stay */
	CHECK(web_view_hide(WEB_VIEW_CODE, &r, r.id) == WEB_VIEW_NONE);
	CHECK(web_view_hide(WEB_VIEW_WAIT, &r, r.id) == WEB_VIEW_NONE);
	CHECK(web_view_hide(WEB_VIEW_NOTE, &r, r.id) == WEB_VIEW_NOTE);
	CHECK(web_view_hide(WEB_VIEW_CODE, &r, "ffffffffffffffff") == WEB_VIEW_CODE);
	CHECK(web_view_hide(WEB_VIEW_CODE, &r, "") == WEB_VIEW_CODE);
	CHECK(web_view_hide(WEB_VIEW_CODE, &r, NULL) == WEB_VIEW_CODE);
	/* The panel stays lit for WEB_AWAKE_S from the first look, not longer */
	CHECK(web_keeps_awake(100, 100));
	CHECK(web_keeps_awake(100, 100 + WEB_AWAKE_S - 1));
	CHECK(!web_keeps_awake(100, 100 + WEB_AWAKE_S));
	/* A key's comment may carry a ? (what replaces a character the screen cannot show) */
	f.comment = "a?b";
	CHECK(web_request_parse(&f, &r));
	f.comment = "a;b";
	CHECK(!web_request_parse(&f, &r));
}

static struct web_fields install_fields(void);

static void test_web_own_accept(void)
{
	struct web_fields f = install_fields();
	struct web_request r;
	const char *sha = "9f2c1b7a3d4e5f609f2c1b7a3d4e5f609f2c1b7a3d4e5f609f2c1b7a3d4e5f60";

	f.expires_at = 1000 + WEB_LIFETIME;       /* made at 1000 */
	CHECK(web_request_parse(&f, &r));
	/* Held at 1000: its own request, for the image the job names */
	CHECK(web_own_accept(&r, 1000, 1001, sha, r.size));
	CHECK(web_own_accept(&r, 1001, 1005, sha, r.size));            /* a second of slack before the hold */
	CHECK(!web_own_accept(&r, 1002, 1005, sha, r.size));           /* made before the hold */
	CHECK(web_own_accept(&r, 1000, 1000 + WEB_ARM_MAX_S, sha, r.size));    /* a download and a copy take minutes */
	CHECK(!web_own_accept(&r, 1000, 1000 + WEB_ARM_MAX_S + 1, sha, r.size));   /* the hold is too old */
	CHECK(!web_own_accept(&r, 1000, 999, sha, r.size));            /* time does not run back */
	CHECK(!web_own_accept(&r, 1000, 1001, "", r.size));            /* the job names no image */
	CHECK(!web_own_accept(&r, 1000, 1001, NULL, r.size));
	CHECK(!web_own_accept(&r, 1000, 1001, sha, 0));
	CHECK(!web_own_accept(&r, 1000, 1001, sha, r.size + 1));       /* another image */
	CHECK(!web_own_accept(&r, 1000, 1001, "0000000000000000000000000000000000000000000000000000000000000000", r.size));
	CHECK(!web_own_accept(NULL, 1000, 1001, sha, r.size));
	f = ssh_fields();
	f.expires_at = 1000 + WEB_LIFETIME;
	CHECK(web_request_parse(&f, &r));
	CHECK(!web_own_accept(&r, 1000, 1001, sha, 1));                /* a key is never the screen's install */
}

/* The hold on Install of an unsigned image: one request, at most 10 min after the hold. */
static void test_own_arm(void)
{
	struct own_arm a = { 0 };

	CHECK(!own_arm_ok(&a, 100));                        /* never held */
	own_arm_hold(&a, 100);
	CHECK(own_arm_ok(&a, 100));
	CHECK(own_arm_ok(&a, 100 + WEB_ARM_MAX_S));         /* a long download and the copy fit */
	CHECK(!own_arm_ok(&a, 100 + WEB_ARM_MAX_S + 1));    /* the hold is too old */
	own_arm_disarm(&a);                                 /* read once */
	CHECK(!own_arm_ok(&a, 101));
	own_arm_hold(&a, 4000);                             /* time does not run back */
	CHECK(!own_arm_ok(&a, 3999));
}

/* After Later or Refuse, the web may not pull the screen forward nor light the panel for a while; caps per hour. */
static void test_web_pace(void)
{
	struct web_pace p = { 0 };
	int i;

	CHECK(web_pace_pull_ok(&p, 50) && web_pace_lit_ok(&p, 50));
	web_pace_dismiss(&p, 100);
	CHECK(!web_pace_pull_ok(&p, 100));
	CHECK(!web_pace_pull_ok(&p, 100 + WEB_BACKOFF_MIN - 1));
	CHECK(web_pace_pull_ok(&p, 100 + WEB_BACKOFF_MIN));
	/* dismissing again doubles, up to an hour */
	web_pace_dismiss(&p, 1000);
	CHECK(!web_pace_pull_ok(&p, 1000 + 2 * WEB_BACKOFF_MIN - 1));
	CHECK(web_pace_pull_ok(&p, 1000 + 2 * WEB_BACKOFF_MIN));
	web_pace_dismiss(&p, 5000);
	CHECK(!web_pace_pull_ok(&p, 5000 + 4 * WEB_BACKOFF_MIN - 1));
	web_pace_dismiss(&p, 9000);
	CHECK(!web_pace_pull_ok(&p, 9000 + WEB_BACKOFF_MAX - 1));
	CHECK(web_pace_pull_ok(&p, 9000 + WEB_BACKOFF_MAX));
	web_pace_dismiss(&p, 20000);
	CHECK(!web_pace_pull_ok(&p, 20000 + WEB_BACKOFF_MAX - 1));   /* stays at an hour */
	CHECK(web_pace_pull_ok(&p, 20000 + WEB_BACKOFF_MAX));
	/* a used code (or a tap on the chip) starts over */
	web_pace_reset(&p);
	CHECK(web_pace_pull_ok(&p, 20001));
	web_pace_dismiss(&p, 20001);
	CHECK(!web_pace_pull_ok(&p, 20001 + WEB_BACKOFF_MIN - 1));
	CHECK(web_pace_pull_ok(&p, 20001 + WEB_BACKOFF_MIN));

	/* the panel is not lit for a new request in the backoff either */
	memset(&p, 0, sizeof(p));
	web_pace_dismiss(&p, 100);
	CHECK(!web_pace_lit_ok(&p, 100 + WEB_BACKOFF_MIN - 1));
	CHECK(web_pace_lit_ok(&p, 100 + WEB_BACKOFF_MIN));
	web_pace_reset(&p);
	CHECK(web_pace_lit_ok(&p, 101));

	/* At most 4 pull-forwards in any hour */
	memset(&p, 0, sizeof(p));
	for (i = 0; i < WEB_PULLS_PER_HOUR; i++) {
		CHECK(web_pace_pull_ok(&p, 100 + i * 20));
		web_pace_pulled(&p, 100 + i * 20);
	}
	CHECK(!web_pace_pull_ok(&p, 200));
	CHECK(!web_pace_pull_ok(&p, 100 + 3600 - 1));
	CHECK(web_pace_pull_ok(&p, 100 + 3600));             /* the first left the hour */
	web_pace_pulled(&p, 100 + 3600);
	CHECK(!web_pace_pull_ok(&p, 100 + 3600 + 1));        /* 120, 140, 160 and the new one */
	CHECK(web_pace_pull_ok(&p, 120 + 3600));
	web_pace_reset(&p);                                  /* a reset does not give the caps back */
	CHECK(!web_pace_pull_ok(&p, 100 + 3600 + 1));

	/* At most 5 min lit per hour */
	memset(&p, 0, sizeof(p));
	for (i = 0; i < 299; i++) {
		CHECK(web_pace_lit_ok(&p, 100 + i));
		web_pace_lit(&p, 100 + i, 1);
	}
	CHECK(web_pace_lit_ok(&p, 399));
	web_pace_lit(&p, 399, 1);
	CHECK(!web_pace_lit_ok(&p, 400));
	CHECK(!web_pace_lit_ok(&p, 3000));
	CHECK(web_pace_lit_ok(&p, 100 + 3600));              /* the hour that began at the first light is over */
	web_pace_lit(&p, 100 + 3600, 1);
	CHECK(web_pace_lit_ok(&p, 100 + 3601));
}

/* The chip on the home screen: a request that is live and could be read, but is not in front. */
static void test_web_chip(void)
{
	struct web_fields f = ssh_fields();
	struct web_request r;

	CHECK(web_request_parse(&f, &r));
	web_own_id_set("");
	CHECK(web_chip_visible(&r, 700, false, NULL));
	CHECK(!web_chip_visible(NULL, 700, false, NULL));
	CHECK(!web_chip_visible(&r, 1001, false, NULL));            /* expired */
	CHECK(!web_chip_visible(&r, 700, true, NULL));              /* locked: the PIN pad has its note, no code */
	CHECK(!web_chip_visible(&r, 700, false, r.id));             /* refused here */
	web_own_id_set(r.id);
	CHECK(!web_chip_visible(&r, 700, false, NULL));             /* the screen's own install */
	web_own_id_set("");
}

/* Button recovery: the daemon's view file, and what the screen says of it. */
#define BR_OPEN_TEXT(pr, ask, conf, last) \
	"{\"phase\":\"open\",\"until\":1600,\"presses\":" pr ",\"asking\":" ask ",\"confirmed\":" conf ",\"last\":" last "}\n"

static void test_button_recovery_parse(void)
{
	static const char *const bad[] = {
		"", "{", "null", "[]",
		BR_OPEN_TEXT("0", "0", "false", "null") "x",                              /* trailing text */
		"{\"phase\":\"open\",\"until\":1600,\"presses\":0,\"asking\":0,\"confirmed\":false,\"last\":null",  /* cut short */
		"{\"phase\":\"waiting\",\"until\":1600,\"presses\":0,\"asking\":0,\"confirmed\":false,\"last\":null}\n",
		"{\"phase\":\"OPEN\",\"until\":1600,\"presses\":0,\"asking\":0,\"confirmed\":false,\"last\":null}\n",
		"{\"phase\":\"open\",\"until\":-1,\"presses\":0,\"asking\":0,\"confirmed\":false,\"last\":null}\n",
		"{\"phase\":\"open\",\"until\":.5,\"presses\":0,\"asking\":0,\"confirmed\":false,\"last\":null}\n",     /* leading point */
		"{\"phase\":\"open\",\"until\":1600.,\"presses\":0,\"asking\":0,\"confirmed\":false,\"last\":null}\n",    /* no fraction digits */
		"{\"phase\":\"open\",\"until\":1600.123456789012345678,\"presses\":0,\"asking\":0,\"confirmed\":false,\"last\":null}\n", /* 18 */
		"{\"phase\":\"open\",\"until\":12345678901.5,\"presses\":0,\"asking\":0,\"confirmed\":false,\"last\":null}\n",
		"{\"phase\":\"open\",\"until\":1.5e3,\"presses\":0,\"asking\":0,\"confirmed\":false,\"last\":null}\n",
		"{\"phase\":\"open\",\"until\":1600.5.5,\"presses\":0,\"asking\":0,\"confirmed\":false,\"last\":null}\n",
		"{\"phase\":\"open\",\"until\":-1600.5,\"presses\":0,\"asking\":0,\"confirmed\":false,\"last\":null}\n",
		"{\"phase\":\"open\",\"until\":1600,\"presses\":1.0,\"asking\":0,\"confirmed\":false,\"last\":null}\n",     /* a count is whole */
		"{\"phase\":\"open\",\"until\":1600,\"presses\":0,\"asking\":2.5,\"confirmed\":false,\"last\":null}\n",
		"{\"phase\":\"open\",\"until\":1e3,\"presses\":0,\"asking\":0,\"confirmed\":false,\"last\":null}\n",
		"{\"phase\":\"open\",\"until\":\"1600\",\"presses\":0,\"asking\":0,\"confirmed\":false,\"last\":null}\n",
		"{\"phase\":\"open\",\"until\":1600,\"presses\":-1,\"asking\":0,\"confirmed\":false,\"last\":null}\n",
		"{\"phase\":\"open\",\"until\":1600,\"presses\":10000,\"asking\":0,\"confirmed\":false,\"last\":null}\n",
		"{\"phase\":\"open\",\"until\":1600,\"presses\":0,\"asking\":10000,\"confirmed\":false,\"last\":null}\n",
		"{\"phase\":\"open\",\"until\":1600,\"presses\":0,\"asking\":0,\"confirmed\":0,\"last\":null}\n",
		"{\"phase\":\"open\",\"until\":1600,\"presses\":0,\"asking\":0,\"confirmed\":\"false\",\"last\":null}\n",
		"{\"phase\":\"open\",\"until\":1600,\"presses\":0,\"asking\":0,\"confirmed\":false}\n",   /* no last */
		"{\"phase\":\"open\",\"until\":1600,\"presses\":0,\"asking\":0,\"last\":null}\n",      /* no confirmed */
		"{\"until\":1600,\"presses\":0,\"asking\":0,\"confirmed\":false,\"last\":null}\n",     /* no phase */
		BR_OPEN_TEXT("0", "0", "false", "{\"result\":\"won\",\"at\":1500}"),                   /* unknown result */
		BR_OPEN_TEXT("0", "0", "false", "{\"result\":\"refused\",\"reason\":\"far\",\"at\":1500}"),
		BR_OPEN_TEXT("0", "0", "false", "{\"result\":\"refused\",\"reason\":\"two\"}"),         /* no at */
		BR_OPEN_TEXT("0", "0", "false", "{\"result\":\"refused\",\"reason\":\"two\",\"at\":-5}"),
		BR_OPEN_TEXT("0", "0", "false", "{\"result\":\"refused\",\"reason\":\"two\",\"at\":1.5.1}"),
		BR_OPEN_TEXT("0", "0", "false", "{\"result\":\"refused\",\"reason\":\"two\",\"at\":1500,\"x\":1}"),
		BR_OPEN_TEXT("0", "0", "false", "nul"),
		/* until is a number only while open, and null otherwise */
		"{\"phase\":\"open\",\"until\":null,\"presses\":0,\"asking\":0,\"confirmed\":false,\"last\":null}\n",
		"{\"phase\":\"closed\",\"until\":1600,\"presses\":0,\"asking\":0,\"confirmed\":false,\"last\":null}\n",
		"{\"phase\":\"resetting\",\"until\":1600,\"presses\":0,\"asking\":0,\"confirmed\":false,\"last\":null}\n",
		"{\"phase\":\"closed\",\"until\":\"null\",\"presses\":0,\"asking\":0,\"confirmed\":false,\"last\":null}\n",
		"{\"phase\":\"closed\",\"until\":nul,\"presses\":0,\"asking\":0,\"confirmed\":false,\"last\":null}\n",
		/* asking and confirmed are 0 and false unless open */
		"{\"phase\":\"resetting\",\"until\":null,\"presses\":0,\"asking\":1,\"confirmed\":false,\"last\":null}\n",
		"{\"phase\":\"closed\",\"until\":null,\"presses\":0,\"asking\":0,\"confirmed\":true,\"last\":null}\n",
		/* a key twice, a missing key, an object where a scalar is */
		"{\"phase\":\"open\",\"phase\":\"open\",\"until\":1600,\"presses\":0,\"asking\":0,\"confirmed\":false,\"last\":null}\n",
		"{\"phase\":\"open\",\"until\":1600,\"presses\":0,\"asking\":0,\"confirmed\":false,\"last\":null,\"extra\":1}\n",
		"{\"phase\":\"open\",\"until\":{},\"presses\":0,\"asking\":0,\"confirmed\":false,\"last\":null}\n",
		"{\"phase\":\"open\",\"until\":1600,\"presses\":0,\"asking\":0,\"confirmed\":false,\"last\":{\"result\":\"second\",\"at\":1,\"at\":2}}\n",
		/* a reason is a known word or empty, never other */
		BR_OPEN_TEXT("0", "0", "false", "{\"result\":\"refused\",\"reason\":\"Two\",\"at\":9}"),
	};
	struct button_recovery_view v;
	size_t i;

	for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
		memset(&v, 0, sizeof(v));
		v.phase = BRP_OPEN;
		CHECK(!button_recovery_parse(bad[i], &v));
		CHECK(v.phase == BRP_NONE);
	}
	/* What the daemon writes */
	CHECK(button_recovery_parse(BR_OPEN_TEXT("0", "0", "false", "null"), &v));
	CHECK(v.phase == BRP_OPEN && v.until == 1600 && v.presses == 0 && v.asking == 0 && !v.confirmed &&
	      v.last == BRL_NULL);
	CHECK(button_recovery_parse(BR_OPEN_TEXT("3", "2", "true", "{\"result\":\"refused\",\"reason\":\"two\",\"at\":1550}"), &v));
	CHECK(v.presses == 3 && v.asking == 2 && v.confirmed && v.last == BRL_REFUSED && v.reason == BRR_TWO &&
	      v.last_at == 1550);
	CHECK(button_recovery_parse(BR_OPEN_TEXT("0", "1", "false", "{\"result\":\"refused\",\"reason\":\"count\",\"at\":9}"), &v));
	CHECK(v.reason == BRR_COUNT);
	CHECK(button_recovery_parse(BR_OPEN_TEXT("0", "1", "false", "{\"result\":\"refused\",\"reason\":\"expired\",\"at\":9}"), &v));
	CHECK(v.reason == BRR_EXPIRED);
	CHECK(button_recovery_parse(BR_OPEN_TEXT("0", "1", "false", "{\"result\":\"second\",\"at\":9}"), &v));
	CHECK(v.last == BRL_SECOND && v.reason == BRR_NONE);
	/* The reason is read wherever it comes, and means something only on a refusal */
	CHECK(button_recovery_parse(BR_OPEN_TEXT("0", "1", "false", "{\"result\":\"second\",\"reason\":\"two\",\"at\":9}"), &v));
	CHECK(v.last == BRL_SECOND && v.reason == BRR_TWO);
	CHECK(button_recovery_parse(BR_OPEN_TEXT("0", "1", "false", "{\"result\":\"refused\",\"at\":9}"), &v));
	CHECK(v.last == BRL_REFUSED && v.reason == BRR_NONE);
	CHECK(button_recovery_parse(BR_OPEN_TEXT("0", "1", "false", "{\"result\":\"confirmed\",\"at\":9}"), &v));
	CHECK(v.last == BRL_CONFIRMED);
	CHECK(button_recovery_parse(BR_OPEN_TEXT("0", "1", "false", "{\"result\":\"none\",\"at\":9}"), &v));
	CHECK(v.last == BRL_NONE_RESULT);
	/* Resetting and closed have no end: until is null */
	CHECK(button_recovery_parse("{\"phase\":\"resetting\",\"until\":null,\"presses\":0,\"asking\":0,\"confirmed\":false,\"last\":null}", &v));
	CHECK(v.phase == BRP_RESETTING && !v.has_until);
	CHECK(button_recovery_parse("{\"phase\":\"closed\",\"until\":null,\"presses\":0,\"asking\":0,\"confirmed\":false,\"last\":null}\n", &v));
	CHECK(v.phase == BRP_CLOSED && !v.has_until);
	/* A refusal with an empty reason is a refusal with no reason */
	CHECK(button_recovery_parse("{\"phase\":\"open\",\"until\":1600,\"presses\":0,\"asking\":1,\"confirmed\":false,\"last\":{\"result\":\"refused\",\"reason\":\"\",\"at\":1590}}\n", &v));
	CHECK(v.has_until && v.until == 1600 && v.last == BRL_REFUSED && v.reason == BRR_NONE && v.last_at == 1590);
	/* The daemon's literal output (json.dumps of a CLOCK_BOOTTIME float): fractions and "1834.0" are seconds too */
	CHECK(button_recovery_parse("{\"phase\":\"resetting\",\"until\":null,\"presses\":0,\"asking\":0,\"confirmed\":false,\"last\":null}", &v));
	CHECK(v.phase == BRP_RESETTING && !v.has_until);
	CHECK(button_recovery_parse("{\"phase\":\"open\",\"until\":533765.008019,\"presses\":0,\"asking\":0,\"confirmed\":false,\"last\":null}", &v));
	CHECK(v.phase == BRP_OPEN && v.has_until && v.until > 533765.008 && v.until < 533765.00802);
	CHECK(button_recovery_parse("{\"phase\":\"open\",\"until\":1834.0,\"presses\":2,\"asking\":1,\"confirmed\":false,\"last\":{\"result\":\"refused\",\"reason\":\"two\",\"at\":533165}}", &v));
	CHECK(v.until == 1834 && v.presses == 2 && v.asking == 1 && v.last == BRL_REFUSED && v.reason == BRR_TWO &&
	      v.last_at == 533165);
	CHECK(button_recovery_parse("{\"phase\":\"open\",\"until\":1834.5,\"presses\":0,\"asking\":1,\"confirmed\":false,\"last\":{\"result\":\"refused\",\"reason\":\"count\",\"at\":1700.250000001}}", &v));
	CHECK(v.last_at > 1700.25 && v.last_at < 1700.2501);
	CHECK(button_recovery_parse("{\"phase\":\"closed\",\"until\":null,\"presses\":0,\"asking\":0,\"confirmed\":false,\"last\":{\"result\":\"second\",\"reason\":\"\",\"at\":533165}}", &v));
	CHECK(v.phase == BRP_CLOSED && v.last == BRL_SECOND && v.reason == BRR_NONE);
	/* Python's shortest repr has up to 17 fraction digits: the first 9 count */
	CHECK(button_recovery_parse("{\"phase\":\"open\",\"until\":1514.9935834359999,\"presses\":0,\"asking\":0,\"confirmed\":false,\"last\":null}", &v));
	CHECK(v.until > 1514.9935834 && v.until < 1514.9935835);
	CHECK(button_recovery_parse("{\"phase\":\"open\",\"until\":4541.128318925999,\"presses\":0,\"asking\":0,\"confirmed\":false,\"last\":{\"result\":\"second\",\"at\":4541.12831892599999}}", &v));
	CHECK(v.until > 4541.12831892 && v.until < 4541.12831893 && v.last_at > 4541.1283189 && v.last_at < 4541.1283190);
	CHECK(button_recovery_parse("{\"phase\":\"open\",\"until\":1.12345678901234567,\"presses\":0,\"asking\":0,\"confirmed\":false,\"last\":null}", &v));   /* 17 */
	/* Ten digits before the point, and the fraction up to 17 digits, are the limit */
	CHECK(button_recovery_parse("{\"phase\":\"open\",\"until\":9999999999.999999999,\"presses\":0,\"asking\":0,\"confirmed\":false,\"last\":null}", &v));
	/* Keys in any order, and white space between the tokens */
	CHECK(button_recovery_parse("{\"last\":null,\"confirmed\":true,\"asking\":2,\"presses\":4,\"until\":1600,\"phase\":\"open\"}", &v));
	CHECK(v.phase == BRP_OPEN && v.has_until && v.until == 1600 && v.presses == 4 && v.asking == 2 && v.confirmed &&
	      v.last == BRL_NULL);
	CHECK(button_recovery_parse("{ \"phase\" : \"open\",\n  \"until\": 1600, \"presses\": 0, \"asking\": 1,\n"
				    "  \"confirmed\": false, \"last\": { \"at\": 1590, \"reason\": \"count\", \"result\": \"refused\" }\n}\n", &v));
	CHECK(v.last == BRL_REFUSED && v.reason == BRR_COUNT && v.last_at == 1590);
	/* A reason that is null or missing is no reason either */
	CHECK(button_recovery_parse("{\"phase\":\"open\",\"until\":1600,\"presses\":0,\"asking\":1,\"confirmed\":false,\"last\":{\"result\":\"refused\",\"reason\":null,\"at\":1}}", &v));
	CHECK(v.last == BRL_REFUSED && v.reason == BRR_NONE);
	/* A closed window keeps its last result, and a new gesture clears it */
	CHECK(button_recovery_parse("{\"phase\":\"closed\",\"until\":null,\"presses\":0,\"asking\":0,\"confirmed\":false,\"last\":{\"result\":\"confirmed\",\"reason\":\"\",\"at\":1590}}\n", &v));
	CHECK(v.phase == BRP_CLOSED && v.last == BRL_CONFIRMED);
}

static struct button_recovery_view brv(enum br_phase phase, int presses, int asking, bool confirmed)
{
	struct button_recovery_view v = { .phase = phase, .until = 1600, .has_until = phase == BRP_OPEN,
					  .presses = presses, .asking = asking, .confirmed = confirmed };

	return v;
}

static void test_button_recovery_state(void)
{
	struct button_recovery_view v;

	/* Not shown: closed, no file, the window past */
	v = brv(BRP_CLOSED, 0, 0, false);
	CHECK(button_recovery_state(&v, 1000) == BR_HIDDEN);
	v = brv(BRP_NONE, 0, 0, false);
	CHECK(button_recovery_state(&v, 1000) == BR_HIDDEN);
	v = brv(BRP_OPEN, 0, 1, false);
	CHECK(button_recovery_state(&v, 1599) == BR_ASKING);
	CHECK(button_recovery_state(&v, 1600) == BR_HIDDEN);
	CHECK(button_recovery_state(&v, 1700) == BR_HIDDEN);
	v = brv(BRP_RESETTING, 0, 0, false);
	CHECK(button_recovery_state(&v, 1000) == BR_RESETTING);
	CHECK(button_recovery_state(&v, 5000) == BR_RESETTING);   /* no end of its own: the file says when it is over */
	v = brv(BRP_OPEN, 0, 0, false);
	v.has_until = false;                                      /* an open window with no end is not believed */
	CHECK(button_recovery_state(&v, 1000) == BR_HIDDEN);
	/* Open with nothing going on */
	v = brv(BRP_OPEN, 0, 0, false);
	CHECK(button_recovery_state(&v, 1000) == BR_OPEN);
	/* Confirmed beats everything, then presses, then a recent refusal, then asking */
	v = brv(BRP_OPEN, 3, 2, true);
	v.last = BRL_REFUSED; v.reason = BRR_TWO; v.last_at = 995;
	CHECK(button_recovery_state(&v, 1000) == BR_CONFIRMED);
	v.confirmed = false;
	CHECK(button_recovery_state(&v, 1000) == BR_PRESSING);
	v.presses = 0;
	CHECK(button_recovery_state(&v, 1000) == BR_TWO);
	v.reason = BRR_COUNT;
	CHECK(button_recovery_state(&v, 1000) == BR_COUNT);
	v.reason = BRR_EXPIRED;
	CHECK(button_recovery_state(&v, 1000) == BR_ASKING);
	v.asking = 0;
	CHECK(button_recovery_state(&v, 1000) == BR_OPEN);
	/* A refusal is said for 20 s, then the screen says what is there now */
	v.reason = BRR_TWO;
	v.asking = 1;
	CHECK(button_recovery_state(&v, 1015) == BR_TWO);     /* 20 s old */
	CHECK(button_recovery_state(&v, 1016) == BR_ASKING);
	v.reason = BRR_COUNT;
	CHECK(button_recovery_state(&v, 1015) == BR_COUNT);
	CHECK(button_recovery_state(&v, 1016) == BR_ASKING);
	/* A refusal that says it is from the future is not believed */
	v.last_at = 1100;
	CHECK(button_recovery_state(&v, 1000) == BR_ASKING);
	/* Other results do not show a refusal */
	v.last_at = 995;
	v.last = BRL_SECOND; v.reason = BRR_NONE;
	CHECK(button_recovery_state(&v, 1000) == BR_ASKING);
	v.last = BRL_CONFIRMED;
	CHECK(button_recovery_state(&v, 1000) == BR_ASKING);
	/* A window that is not open shows no result of its own: resetting stays resetting */
	v = brv(BRP_RESETTING, 2, 1, true);
	v.last = BRL_REFUSED; v.reason = BRR_TWO; v.last_at = 995;
	CHECK(button_recovery_state(&v, 1000) == BR_RESETTING);
}

static void test_button_recovery_left(void)
{
	struct button_recovery_view v = brv(BRP_OPEN, 0, 0, false);

	CHECK(button_recovery_left(&v, 1000) == 600);
	CHECK(button_recovery_left(&v, 1000.5) == 600);   /* rounded up */
	CHECK(button_recovery_left(&v, 1599.2) == 1);
	CHECK(button_recovery_left(&v, 1600) == 0);
	CHECK(button_recovery_left(&v, 2000) == 0);
	v.until = 999999;
	CHECK(button_recovery_left(&v, 0) == 600);        /* never more than the window */
	v = brv(BRP_RESETTING, 0, 0, false);
	CHECK(button_recovery_left(&v, 1000) == 0);       /* no end to count to */
}

/* "Back" hides the screen until the phase or the last result is another one. */
static void test_button_recovery_dismiss(void)
{
	struct button_recovery_view a = brv(BRP_OPEN, 0, 1, false), b = a;

	CHECK(button_recovery_same_event(&a, &b));
	b.asking = 2; b.until = 1601; b.confirmed = true;     /* other counters are not events */
	CHECK(button_recovery_same_event(&a, &b));
	b.asking = 0;                                         /* a fall is not one either */
	CHECK(button_recovery_same_event(&a, &b));
	b.phase = BRP_RESETTING;
	CHECK(!button_recovery_same_event(&a, &b));
	b = a;
	b.last = BRL_REFUSED; b.reason = BRR_TWO; b.last_at = 1500;
	CHECK(!button_recovery_same_event(&a, &b));
	a = b;
	CHECK(button_recovery_same_event(&a, &b));
	b.last_at = 1520;
	CHECK(!button_recovery_same_event(&a, &b));
	b = a;
	b.reason = BRR_COUNT;
	CHECK(!button_recovery_same_event(&a, &b));
	/* A browser that asks, or presses that start, bring it back; asking or presses already counted do not */
	a = brv(BRP_OPEN, 0, 0, false);
	b = a;
	b.asking = 1;
	CHECK(!button_recovery_same_event(&a, &b));
	b = a;
	b.presses = 1;
	CHECK(!button_recovery_same_event(&a, &b));
	a = brv(BRP_OPEN, 3, 1, false);
	b = a;
	b.presses = 5; b.asking = 2;
	CHECK(button_recovery_same_event(&a, &b));
}

/* The factory reset's countdown while the recovery window is open: a short press is the recovery's. */
static void test_reset_held_shown(void)
{
	CHECK(!reset_held_shown(0, false));
	CHECK(!reset_held_shown(0, true));
	CHECK(reset_held_shown(1, false));
	CHECK(reset_held_shown(999, false));
	CHECK(!reset_held_shown(999, true));
	CHECK(reset_held_shown(1000, true));
	CHECK(reset_held_shown(9999, true));
	CHECK(reset_held_shown(9999, false));
}

/* The give-up counts from the start of a resetting, and again from a new gesture's. */
static void test_button_recovery_resetting_since(void)
{
	struct button_recovery_view prev = brv(BRP_RESETTING, 0, 0, false), cur = prev;

	CHECK(button_recovery_resetting_since(0, &prev, &cur, 500) == 500);       /* first seen */
	CHECK(button_recovery_resetting_since(500, &prev, &cur, 600) == 500);     /* unchanged */
	cur = brv(BRP_OPEN, 0, 0, false);
	CHECK(button_recovery_resetting_since(500, &prev, &cur, 600) == 0);       /* not resetting */
	cur = brv(BRP_CLOSED, 0, 0, false);
	CHECK(button_recovery_resetting_since(500, &prev, &cur, 600) == 0);
	/* A new gesture clears last (non-null to null): counted again, though resetting went on */
	prev = brv(BRP_RESETTING, 0, 0, false);
	prev.last = BRL_REFUSED; prev.reason = BRR_TWO; prev.last_at = 400;
	cur = brv(BRP_RESETTING, 0, 0, false);
	CHECK(button_recovery_resetting_since(500, &prev, &cur, 900) == 900);
	/* A last that stays null, or goes from null to something, does not */
	prev = cur;
	CHECK(button_recovery_resetting_since(500, &prev, &cur, 900) == 500);
	cur.last = BRL_SECOND;
	CHECK(button_recovery_resetting_since(500, &prev, &cur, 900) == 500);
}

/* A resetting that lasts is a daemon that died: given up on, counted from when the screen first saw it. */
static void test_button_recovery_resetting_give_up(void)
{
	struct button_recovery_view v = brv(BRP_RESETTING, 0, 0, false);

	v.resetting_since = 1000;
	CHECK(button_recovery_state(&v, 1000) == BR_RESETTING);
	CHECK(button_recovery_state(&v, 1360) == BR_RESETTING);
	CHECK(button_recovery_state(&v, 1360.5) == BR_HIDDEN);
	CHECK(button_recovery_state(&v, 9000) == BR_HIDDEN);
	v.resetting_since = 0;                               /* not counted yet */
	CHECK(button_recovery_state(&v, 9000) == BR_RESETTING);
	/* The open window has its own end, and no give-up */
	v = brv(BRP_OPEN, 0, 0, false);
	v.resetting_since = 1;
	CHECK(button_recovery_state(&v, 1500) == BR_OPEN);
}

/* Every cut of a valid text, in a buffer of exactly its size, and mutations of it: no read past the end (run under
 * the sanitizers), and nothing but the whole text is taken. */
static void test_button_recovery_fuzz(void)
{
	static const char *const valid[] = {
		"{\"phase\":\"open\",\"until\":533765.008019,\"presses\":2,\"asking\":1,\"confirmed\":false,"
		"\"last\":{\"result\":\"refused\",\"reason\":\"two\",\"at\":533165}}\n",
		"{\"phase\":\"closed\",\"until\":null,\"presses\":0,\"asking\":0,\"confirmed\":false,\"last\":null}",
	};
	struct button_recovery_view v;
	unsigned seed = 12345;
	size_t t, i, len, n;
	char *buf;

	for (t = 0; t < sizeof(valid) / sizeof(valid[0]); t++) {
		len = strlen(valid[t]);
		for (n = 0; n <= len; n++) {
			buf = malloc(n + 1);
			memcpy(buf, valid[t], n);
			buf[n] = '\0';
			/* The closed text has no newline, so its only complete cut is the whole one; the other has two */
			if (n < len - (valid[t][len - 1] == '\n' ? 1 : 0))
				CHECK(!button_recovery_parse(buf, &v));
			else
				CHECK(button_recovery_parse(buf, &v));
			free(buf);
		}
		for (i = 0; i < 4000; i++) {
			buf = malloc(len + 1);
			memcpy(buf, valid[t], len + 1);
			seed = seed * 1103515245u + 12345u;
			buf[(seed >> 8) % len] = (char)(seed >> 3);
			if ((seed >> 5) & 1) {
				seed = seed * 1103515245u + 12345u;
				buf[(seed >> 8) % len] = "{}\":,.-e 0"[(seed >> 4) % 10];
			}
			button_recovery_parse(buf, &v);          /* only that it ends, inside the buffer */
			free(buf);
		}
	}
}

static void br_put(const char *path, const char *text);

/* A file of 511 bytes that is valid is taken, one of 512 is not; a NUL in the middle makes it not valid. */
static void test_button_recovery_file_size(void)
{
	char dir[] = "/tmp/rm10-btn-XXXXXX", file[128], big[BTNREAD_MAX + 1];
	struct button_recovery_view v;
	const char *ok = BR_OPEN_TEXT("1", "2", "false", "null");
	size_t pad;

	CHECK(mkdtemp(dir) != NULL);
	snprintf(file, sizeof(file), "%s/view.json", dir);
	/* White space after the object is allowed: pad a valid text to the size wanted */
	for (pad = BTNREAD_MAX - 1; pad <= BTNREAD_MAX; pad++) {
		memset(big, ' ', sizeof(big));
		memcpy(big, ok, strlen(ok) - 1);
		big[pad] = '\0';
		br_put(file, big);
		btnread_read_file(file, &v);
		CHECK(pad == BTNREAD_MAX - 1 ? v.phase == BRP_OPEN : v.phase == BRP_NONE);
	}
	{
		FILE *f = fopen(file, "w");

		CHECK(f != NULL);
		if (f) {
			fwrite(ok, 1, strlen(ok) - 1, f);       /* the whole object, then a NUL, then more */
			fputc('\0', f);
			fputc('x', f);
			fclose(f);
		}
		btnread_read_file(file, &v);
		CHECK(v.phase == BRP_NONE);
	}
	unlink(file);
	rmdir(dir);
}

/* The file reader: a symlink, a file that is too big and a text that is not the daemon's say nothing. */
static void br_put(const char *path, const char *text)
{
	FILE *f = fopen(path, "w");

	if (f) {
		fputs(text, f);
		fclose(f);
	}
}

static void test_button_recovery_file(void)
{
	char dir[] = "/tmp/rm10-btn-XXXXXX", file[128], link[128], big[BTNREAD_MAX + 64];
	struct button_recovery_view v;
	const char *ok = BR_OPEN_TEXT("1", "2", "false", "null");

	CHECK(mkdtemp(dir) != NULL);
	snprintf(file, sizeof(file), "%s/view.json", dir);
	snprintf(link, sizeof(link), "%s/link.json", dir);
	btnread_read_file(file, &v);
	CHECK(v.phase == BRP_NONE);                 /* no file */
	br_put(file, ok);
	btnread_read_file(file, &v);
	CHECK(v.phase == BRP_OPEN && v.presses == 1 && v.asking == 2);
	CHECK(symlink(file, link) == 0);
	btnread_read_file(link, &v);
	CHECK(v.phase == BRP_NONE);                 /* a symlink */
	br_put(file, "");
	btnread_read_file(file, &v);
	CHECK(v.phase == BRP_NONE);                 /* empty */
	br_put(file, "{\"phase\":\"open\"");
	btnread_read_file(file, &v);
	CHECK(v.phase == BRP_NONE);                 /* cut short */
	memset(big, ' ', sizeof(big));
	big[sizeof(big) - 1] = '\0';
	memcpy(big, ok, strlen(ok) - 1);            /* valid text, then spaces: too big and not exact */
	br_put(file, big);
	btnread_read_file(file, &v);
	CHECK(v.phase == BRP_NONE);
	unlink(link);
	unlink(file);
	rmdir(dir);
}

static void test_moonlight(void)
{
	struct ml_status s;
	struct state st = { 0 };
	char buf[96];

	CHECK(ml_status_parse(
		"{\"running\":true,\"active\":true,\"width\":2304,\"height\":1440,\"fps\":60,"
		"\"kbps\":40000,\"rtt_ms\":3,\"gaps\":1,\"pair_seq\":7,"
		"\"pair_id\":\"abc_12-Z\",\"pair_ip\":\"192.168.1.50\",\"pair_expires\":1234}\n", &s));
	CHECK(s.running && s.active && s.width == 2304 && s.height == 1440 && s.fps == 60);
	CHECK(s.kbps == 40000 && s.rtt_ms == 3 && s.gaps == 1);
	CHECK(s.pair.pending && s.pair.seq == 7 && s.pair.expires_at == 1234);
	CHECK_STR(s.pair.id, "abc_12-Z");
	CHECK_STR(s.pair.ip, "192.168.1.50");

	CHECK(ml_status_parse(
		"{\"running\":true,\"active\":false,\"width\":0,\"height\":0,\"fps\":0,"
		"\"kbps\":0,\"rtt_ms\":0,\"gaps\":0,\"pair_seq\":0,"
		"\"pair_id\":\"\",\"pair_ip\":\"\",\"pair_expires\":0}\n", &s));
	CHECK(s.running && !s.active && !s.pair.pending && s.pair.seq == 0);

	/* Reject malformed payloads, invalid chars, and bad pair metadata. */
	CHECK(!ml_status_parse(NULL, &s));
	CHECK(!ml_status_parse("{}", &s));
	CHECK(!ml_status_parse(
		"{\"running\":true,\"active\":false,\"width\":0,\"height\":0,\"fps\":0,"
		"\"kbps\":0,\"rtt_ms\":0,\"gaps\":0,\"pair_seq\":1,"
		"\"pair_id\":\"\",\"pair_ip\":\"192.168.1.50\",\"pair_expires\":100}\n", &s));
	CHECK(!ml_status_parse(
		"{\"running\":true,\"active\":false,\"width\":0,\"height\":0,\"fps\":0,"
		"\"kbps\":0,\"rtt_ms\":0,\"gaps\":0,\"pair_seq\":1,"
		"\"pair_id\":\"bad id\",\"pair_ip\":\"192.168.1.50\",\"pair_expires\":100}\n", &s));
	CHECK(!ml_status_parse(
		"{\"running\":true,\"active\":false,\"width\":0,\"height\":0,\"fps\":0,"
		"\"kbps\":0,\"rtt_ms\":0,\"gaps\":0,\"pair_seq\":1,"
		"\"pair_id\":\"ok\",\"pair_ip\":\"not-an-ip\",\"pair_expires\":100}\n", &s));
	CHECK(!ml_status_parse(
		"{\"running\":true,\"active\":false,\"width\":0,\"height\":0,\"fps\":0,"
		"\"kbps\":0,\"rtt_ms\":0,\"gaps\":0,\"pair_seq\":1,"
		"\"pair_id\":\"ok\",\"pair_ip\":\"10.0.0.2\",\"pair_expires\":0}\n", &s));
	CHECK(!ml_status_parse(
		"{\"running\":true,\"active\":false,\"width\":0,\"height\":0,\"fps\":0,"
		"\"kbps\":9999999,\"rtt_ms\":0,\"gaps\":0,\"pair_seq\":0,"
		"\"pair_id\":\"\",\"pair_ip\":\"\",\"pair_expires\":0}\n", &s));

	st.ml_mode = ML_OFF;
	format_moonlight(buf, sizeof(buf), &st, LANG_EN);
	CHECK_STR(buf, "");
	st.ml_mode = ML_NORMAL;
	format_moonlight(buf, sizeof(buf), &st, LANG_EN);
	CHECK_STR(buf, "ML · NORMAL");
	st.ml_mode = ML_DVBM;
	format_moonlight(buf, sizeof(buf), &st, LANG_PT);
	CHECK_STR(buf, "ML · DVBM");
	st.ml_session = true;
	st.ml_kbps = 40000;
	format_moonlight(buf, sizeof(buf), &st, LANG_EN);
	CHECK_STR(buf, "ML · DVBM · 40 Mb/s");
	st.ml_mode = ML_RGB;
	format_moonlight(buf, sizeof(buf), &st, LANG_EN);
	CHECK_STR(buf, "ML · RGB 4:4:4 · 40 Mb/s");

	{
		struct ml_pair p = { .pending = true, .seq = 4, .id = "dev_1", .ip = "192.168.1.9", .expires_at = 200 };

		CHECK(ml_pair_left(&p, 150) == ML_PAIR_TIMEOUT_S);
		CHECK(ml_pair_left(&p, 189.2) == 11);
		CHECK(ml_pair_left(&p, 200) == 0);
		CHECK(ml_pair_view_of(&p, 190, false, false, 0) == MLP_PROMPT);
		CHECK(ml_pair_view_of(&p, 190, true, false, 0) == MLP_NOTE);
		CHECK(ml_pair_view_of(&p, 190, false, true, 0) == MLP_WAIT);
		CHECK(ml_pair_view_of(&p, 190, false, false, 4) == MLP_NONE);
		CHECK(ml_pair_view_of(&p, 200, false, false, 0) == MLP_NONE);
	}

	CHECK(ml_pin_format(buf, sizeof(buf), 4, "dev_1", "0129"));
	CHECK_STR(buf, "4 dev_1 0129\n");
	CHECK(!ml_pin_format(buf, sizeof(buf), 0, "dev_1", "0129"));
	CHECK(!ml_pin_format(buf, sizeof(buf), 4, "bad id", "0129"));
	CHECK(!ml_pin_format(buf, sizeof(buf), 4, "dev_1", "12a9"));
	CHECK(!ml_pin_format(buf, 8, 4, "dev_1", "0129"));

	CHECK(!ml_capture_busy(false, ML_OFF));
	CHECK(!ml_capture_busy(false, ML_NORMAL));
	CHECK(!ml_capture_busy(false, ML_DVBM));
	CHECK(ml_capture_busy(true, ML_NORMAL));
	CHECK(ml_capture_busy(false, ML_RGB));
}

int main(void)
{
	test_http_status();
	test_wifi_qr();
	test_zones();
	test_blank();
	test_hdr_badge();
	test_texts();
	test_web_parse();
	test_web_format();
	test_web_left();
	test_web_view();
	test_web_later_and_awake();
	test_web_own_accept();
	test_own_arm();
	test_web_pace();
	test_web_chip();
	test_media_row();
	test_settings();
	test_lockout();
	test_touch();
	test_fb();
	test_formats();
	test_update_status();
	test_reset_gave_up();
	test_web_reset_hold();
	test_web_reset_status();
	test_web_reset_stale();
	test_web_reset_end();
	test_web_reset_joined_run();
	test_web_reset_busy();
	test_web_reset_parse();
	test_web_reset_give_up();
	test_button_recovery_parse();
	test_button_recovery_state();
	test_button_recovery_left();
	test_button_recovery_dismiss();
	test_button_recovery_file();
	test_button_recovery_resetting_give_up();
	test_reset_held_shown();
	test_button_recovery_resetting_since();
	test_button_recovery_fuzz();
	test_button_recovery_file_size();
	test_pv_step();
	test_pvshm_same_file();
	test_pvshm_file();
	test_pvshm();
	test_moonlight();
	if (failures) {
		fprintf(stderr, "%d failed\n", failures);
		return 1;
	}
	printf("ok\n");
	return 0;
}
