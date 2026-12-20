/* Desktop tool: draws every screen with sample data into BMP files, to check against the design. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ui.h"

/* A check of the sim that failed: the exit status says so. */
static int sim_failed;

static uint8_t frame[SCREEN_W * SCREEN_H * 4];
static uint8_t draw_buf[SCREEN_W * SCREEN_H * 4] __attribute__((aligned(64)));

static void flush(lv_display_t *disp, const lv_area_t *area, uint8_t *px)
{
	int32_t w = lv_area_get_width(area), y;

	for (y = area->y1; y <= area->y2; y++)
		memcpy(frame + ((size_t)y * SCREEN_W + area->x1) * 4, px + (size_t)(y - area->y1) * w * 4, (size_t)w * 4);
	lv_display_flush_ready(disp);
}

static void put32(FILE *f, uint32_t v)
{
	fputc(v & 0xff, f);
	fputc(v >> 8 & 0xff, f);
	fputc(v >> 16 & 0xff, f);
	fputc(v >> 24, f);
}

static void write_bmp(const char *path)
{
	FILE *f = fopen(path, "wb");
	uint32_t size = SCREEN_W * SCREEN_H * 4;
	int y;

	if (!f) {
		perror(path);
		exit(1);
	}
	fputs("BM", f);
	put32(f, 54 + size);
	put32(f, 0);
	put32(f, 54);
	put32(f, 40);
	put32(f, SCREEN_W);
	put32(f, (uint32_t)-SCREEN_H); /* top-down */
	fputc(1, f); fputc(0, f);
	fputc(32, f); fputc(0, f);
	put32(f, 0);
	put32(f, size);
	put32(f, 2835);
	put32(f, 2835);
	put32(f, 0);
	put32(f, 0);
	for (y = 0; y < SCREEN_H; y++)
		fwrite(frame + (size_t)y * SCREEN_W * 4, 4, SCREEN_W, f);
	fclose(f);
}

static bool sim_black;  /* the computer's screen is off: an all-black picture */
static bool sim_none;   /* no frame has come yet */

/* A stand-in for the HDMI picture: a desktop with a dark window and a light one. */
static bool sim_take(uint32_t *dst, unsigned *seq)
{
	int x, y;

	if (sim_none)
		return false;
	if (sim_black) {
		for (y = 0; y < 320 * 180; y++)
			dst[y] = 0xFF0C0C0C;
		(*seq)++;
		return true;
	}
	for (y = 0; y < SCREEN_H; y++)
		for (x = 0; x < 320; x++) {
			uint32_t c = 0xFF000000u | (uint32_t)(0x2B - y / 12) << 16 | (uint32_t)(0x3A - y / 12) << 8 |
				     (uint32_t)(0x4A - y / 12);

			if (y < 9)
				c = 0xFF10161C;
			else if (x >= 22 && x < 218 && y >= 22 && y < 146)
				c = y < 32 ? 0xFF1F252B : 0xFF0E1114;
			else if (x >= 228 && x < 302 && y >= 30 && y < 88)
				c = 0xFFE9EEF2;
			if (x >= 30 && x < 30 + 8 * ((y - 36) / 12 % 3 + 4) && y >= 36 && y < 130 && (y - 36) % 12 < 5)
				c = 0xFFB9C4CE;
			dst[y * 320 + x] = c;
		}
	(*seq)++;
	return true;
}

static void sim_want(bool on)
{
}

static void sim_wake(void)
{
}

static const struct tz_zone sim_zone_list[] = {
	{ "America/Araguaina", -180 }, { "America/Argentina/Buenos_Aires", -180 }, { "America/Bahia", -180 },
	{ "America/Belem", -180 }, { "America/Boa_Vista", -240 }, { "America/Campo_Grande", -240 },
	{ "America/Cuiaba", -240 }, { "America/Fortaleza", -180 }, { "America/Manaus", -240 },
	{ "America/Noronha", -120 }, { "America/Sao_Paulo", -180 }, { "Asia/Kolkata", 330 },
	{ "Europe/Lisbon", 0 }, { "UTC", 0 },
};

static int sim_zones(struct tz_zone *out, int max)
{
	int n = (int)(sizeof(sim_zone_list) / sizeof(sim_zone_list[0]));

	memcpy(out, sim_zone_list, sizeof(sim_zone_list));
	return n < max ? n : max;
}

static void sim_set_tz(const char *zone)
{
}

/* A web request as root's file holds it, with seconds left. */
static struct web_request sim_web(bool install, const char *comment, int left)
{
	struct web_fields f = {
		.kind = install ? "install" : "ssh-key", .id = "0123456789abcdef", .code = "527064",
		.fingerprint = "SHA256:7nC2Qk3xAbCdEfGhIjKlMnOpQrStUvWxYz0123456pQ", .comment = comment,
		.sha256 = "9f2c1b7a3d4e5f609f2c1b7a3d4e5f609f2c1b7a3d4e5f609f2c1b7a3d4e5f60",
		.has_size = true, .size = 54700000, .has_expires = true, .expires_at = boot_seconds() + left - 0.5,
	};
	struct web_request r = { 0 };
	static unsigned n;

	if (!web_request_parse(&f, &r))
		(sim_failed = 1, fprintf(stderr, "sim: bad web request\n"));
	/* Each request is a new one: the screen comes forward for an id once */
	snprintf(r.id, sizeof(r.id), "%016x", ++n);
	return r;
}

static void settle(void)
{
	int i;

	for (i = 0; i < 20; i++) {
		lv_tick_inc(30);
		hdmi_tick();
		lv_timer_handler();
	}
	lv_refr_now(NULL);
}

int main(int argc, char **argv)
{
	static const char *const names[SCR_COUNT] = {
		[SCR_BOOTING] = "Booting", [SCR_MAIN] = "Main", [SCR_PANEL] = "Panel",
		[SCR_DEVICE] = "Device", [SCR_ERROR] = "Error", [SCR_OFFLINE] = "Offline", [SCR_WIFI] = "Wifi",
		[SCR_KEYBOARD] = "Keyboard", [SCR_JOINING] = "Joining", [SCR_JOINED] = "SetupDone",
		[SCR_JOIN_FAILED] = "JoinFailed", [SCR_HDMI] = "Hdmi", [SCR_HDMI_PREVIEW] = "HdmiPreview",
		[SCR_CREDITS] = "Credits", [SCR_DISPLAY] = "Display", [SCR_NETWORK] = "Network", [SCR_LOCK] = "Lock", [SCR_ACCESS] = "Serial",
		[SCR_TIMEZONE] = "TimeZone", [SCR_SETUP_CODE] = "SetupCode", [SCR_RESET] = "ResetHold", [SCR_PHONE] = "PhoneStep1", [SCR_UPDATE] = "Update", [SCR_WEB_CODE] = "WebCode", [SCR_WEB_ACCESS] = "WebAccess",
		[SCR_BUTTON_RECOVERY] = "ButtonRecovery", [SCR_FORGOT_PIN] = "ForgotPin",
		[SCR_ML_PAIR] = "MoonlightPair",
	};
	static struct wifi_view wv = {
		.scanned = true, .count = 4, .first_saved = "Home 5G", .job_ssid = "Home 5G",
		.job_error = "Wrong password", .cable_carrier = true, .cable_ip = "192.168.1.50",
		.wifi_ip = "192.168.1.187", .wifi_ssid = "Home 5G",
		.serial = { .known = true, .on = false, .root_password = true },
		.media = { .known = true, .on = true },
		.ssh = { .known = true, .on = false, .has_keys = true },
		.setup_code = "481902", .setup_left = 540,
		.phone = { .on = true, .ssid = "RACKSIDE-3C5A", .password = "k7m2-q9xf-h3pd", .page = "http://10.42.0.1/",
			   .left = 540 },
		.tz_known = true, .tz_zone = "America/Sao_Paulo", .tz_offset = -180, .zones_seq = 1,
		.nets = {
			{ .ssid = "Home 5G", .signal = 82, .sec = SEC_PSK, .saved = true, .saved_id = 0, .current = true },
			{ .ssid = "Home 2.4", .signal = 60, .sec = SEC_PSK, .saved = true, .saved_id = 1 },
			{ .ssid = "Vizinho", .signal = 40, .sec = SEC_SAE, .saved_id = -1 },
			{ .ssid = "Café aberto", .signal = 20, .sec = SEC_OPEN, .saved_id = -1 },
		},
	};
	struct state st = {
		.address = "192.168.1.187", .net = NET_WIFI, .ssid = "Home 5G", .signal_dbm = -60, .wifi_dbm = -59,
		.temp_c = 57, .temp_known = true, .hdmi_signal = true,
		.hdmi_width = 3840, .hdmi_height = 2160, .watching = 1,
		.os_version = "0.10.0-dev.12", .build = "f784024+", .serial = "0123456789ABCDEF",
		.model = "GL-RM10", .hdmi_hz = 60, .hdmi_out_known = true, .hdmi_out_open = false, .video_ready = false, .web_ready = false, .uptime_s = 3 * 86400 + 4 * 3600,
	};
	static const struct {
		const char *name;
		enum net_kind net;
	} homes[] = { { "Main", NET_WIFI }, { "MainCable", NET_CABLE }, { "MainOffline", NET_NONE } };
	struct tm tm = { .tm_year = 126, .tm_mon = 11, .tm_mday = 7, .tm_hour = 17, .tm_min = 39, .tm_isdst = -1 };
	lv_display_t *disp;
	char path[512];
	int i, lang;

	if (argc != 3) {
		fprintf(stderr, "usage: %s FONT_DIR OUT_DIR\n", argv[0]);
		return 2;
	}
	/* Name and host from config/brand.env (SIM_NAME, SIM_HOST): the name stays out of the code. */
	snprintf(st.os_name, sizeof(st.os_name), "%s", getenv("SIM_NAME") ? getenv("SIM_NAME") : "OS");
	snprintf(st.host, sizeof(st.host), "%s", getenv("SIM_HOST") ? getenv("SIM_HOST") : "host");
	setenv("TZ", "UTC", 1);
	st.now = mktime(&tm);

	lv_init();
	disp = lv_display_create(SCREEN_W, SCREEN_H);
	lv_display_set_color_format(disp, LV_COLOR_FORMAT_XRGB8888);
	lv_display_set_buffers(disp, draw_buf, NULL, sizeof(draw_buf), LV_DISPLAY_RENDER_MODE_FULL);
	lv_display_set_flush_cb(disp, flush);
	if (!ui_load_fonts(argv[1]))
		return 1;
	/* The credits list the image build makes (SIM_CREDITS: a copy of it). */
	if (getenv("SIM_CREDITS"))
		ui_credits_path = getenv("SIM_CREDITS");
	ui_preview_ops.want = sim_want;
	ui_preview_ops.take = sim_take;
	ui_preview_ops.wake = sim_wake;
	ui_tz_ops.zones = sim_zones;
	ui_tz_ops.set = sim_set_tz;
	/* A newer release, signed, as the canvas boards Menu, Device and Update draw by default. */
	wv.update = (struct update_view){ .known = true, .current = "0.2.0", .available = "0.3.0", .avail_signed = true,
					  .avail_image = true, .avail_size = 52L << 20, .checked_at = st.now,
					  .job = "idle" };
	ui_init(SCR_MAIN);
	/* With a PIN: Lock draws the PIN pad, Serial and Display their switches as with one. */
	{
		struct settings set = { .lang = LANG_EN, .brightness = 80, .sleep_s = 60 };

		settings_set_pin(&set, "1234");
		display_set(&set);
	}

	/* Every screen in every language: names end in -en, -pt. */
	for (lang = 0; lang < LANG_COUNT; lang++) {
		i18n_set((enum lang)lang);
		ui_rebuild();
		for (i = 0; i < SCR_COUNT; i++) {
			st.net = NET_WIFI;
			st.ml_pair = i == SCR_ML_PAIR ? (struct ml_pair){
				.pending = true, .seq = 1, .id = "sim-client", .ip = "192.168.100.123",
				.expires_at = boot_seconds() + 45,
			} : (struct ml_pair){ 0 };
			ui_update(&st);
			webcode_pace_forget();
			wv.web = i == SCR_WEB_CODE ? sim_web(false, "laptop@home.lan", 300) : (struct web_request){ 0 };
			ui_show((enum screen_id)i);
			/* After the show: the Wi-Fi list resets to Searching when it opens. */
			setup_choose(&wv.nets[0], "minhasenha");
			ui_wifi_update(&wv);
			if (i == SCR_BUTTON_RECOVERY) {
				struct button_recovery_view bv = { .phase = BRP_OPEN, .has_until = true, .until = boot_seconds() + 580.5, .asking = 1 };

				btnrec_sim(&bv, false);
			}
			settle();
			snprintf(path, sizeof(path), "%s/%s-%s.bmp", argv[2], names[i], lang_code((enum lang)lang));
			write_bmp(path);
			/* Showing Lock locks: the screens after it still draw. */
			ui_lock(false);
		}
		wv.web = (struct web_request){ 0 };
		ui_wifi_update(&wv);
		/* A web request for root: an image that is not verified, a key with the longest comment, the last
		 * seconds, and the PIN pad's line while locked (the code stays hidden). WebCode is the key above. */
		{
			static const struct {
				const char *name, *comment;
				bool install, locked;
				int left;
			} webs[] = {
				{ "WebCodeInstall", "", true, false, 120 },
				{ "WebCodeLongComment", "0123456789012345678901234567890123456789012345678901234567890123", false, false, 45 },
				{ "WebCodeNoComment", "", false, false, 61 },
				{ "LockWebNote", "laptop@home.lan", false, true, 200 },
			};
			size_t k;

			for (k = 0; k < sizeof(webs) / sizeof(webs[0]); k++) {
				webcode_pace_forget();
				ui_lock(webs[k].locked);
				ui_show(SCR_MAIN);
				wv.web = sim_web(webs[k].install, webs[k].comment, webs[k].left);
				ui_wifi_update(&wv);
				if (webs[k].locked)
					ui_show(SCR_LOCK);
				settle();
				if (ui_current() != (webs[k].locked ? SCR_LOCK : SCR_WEB_CODE))
					(sim_failed = 1, fprintf(stderr, "sim: %s is not on the screen\n", webs[k].name));
				snprintf(path, sizeof(path), "%s/%s-%s.bmp", argv[2], webs[k].name, lang_code((enum lang)lang));
				write_bmp(path);
				ui_lock(false);
			}
			webcode_pace_forget();
			/* A request that is live and not in front (after Later, or in a backoff): the chip on the home screen. */
			ui_show(SCR_MAIN);
			wv.web = sim_web(false, "laptop@home.lan", 300);
			ui_wifi_update(&wv);                 /* comes forward once ... */
			ui_show(SCR_MAIN);                   /* ... and the person leaves it */
			ui_wifi_update(&wv);
			settle();
			snprintf(path, sizeof(path), "%s/HomeWebChip-%s.bmp", argv[2], lang_code((enum lang)lang));
			write_bmp(path);
			wv.web = (struct web_request){ 0 };
			ui_wifi_update(&wv);
			/* Refused here, or expired: back to the clock. */
			wv.web = sim_web(false, "laptop@home.lan", 300);
			ui_wifi_update(&wv);
			wv.web.expires_at = boot_seconds() - 1;
			ui_wifi_update(&wv);
			if (ui_current() == SCR_WEB_CODE)
				(sim_failed = 1, fprintf(stderr, "sim: an expired request stays on the screen\n"));
			wv.web = (struct web_request){ 0 };
			ui_wifi_update(&wv);
			ui_show(SCR_MAIN);
		}
		ui_show(SCR_MAIN);
		for (i = 1; i < (int)(sizeof(homes) / sizeof(homes[0])); i++) {
			st.net = homes[i].net;
			st.link_mbps = 1000;
			snprintf(st.address, sizeof(st.address), "%s", st.net == NET_NONE ? "" : "192.168.1.187");
			ui_update(&st);
			settle();
			snprintf(path, sizeof(path), "%s/%s-%s.bmp", argv[2], homes[i].name, lang_code((enum lang)lang));
			write_bmp(path);
		}
		snprintf(st.address, sizeof(st.address), "192.168.1.187");
		/* HDMI input without a signal: Wake in place of Preview. */
		st.net = NET_WIFI;
		st.hdmi_signal = false;
		st.watching = 0;
		st.hdmi_out_open = true;
		ui_show(SCR_HDMI);
		/* No signal shows after 1.5 s without one. */
		for (i = 0; i < 4; i++) {
			ui_update(&st);
			settle();
		}
		snprintf(path, sizeof(path), "%s/HdmiNoSignal-%s.bmp", argv[2], lang_code((enum lang)lang));
		write_bmp(path);
		st.hdmi_signal = true;
		st.watching = 1;
		st.hdmi_out_open = false;
		/* HDR: the computer sends bt2020 (3840x2160 at 30 Hz, as the canvas board). */
		st.hdmi_color = COLOR_BT2020;
		st.hdmi_hz = 30;
		ui_show(SCR_HDMI);
		ui_update(&st);
		settle();
		snprintf(path, sizeof(path), "%s/HdmiHdr-%s.bmp", argv[2], lang_code((enum lang)lang));
		write_bmp(path);
		/* A relock: the word is unknown for a moment and the badge stays. */
		st.hdmi_color = COLOR_UNKNOWN;
		ui_update(&st);
		settle();
		snprintf(path, sizeof(path), "%s/HdmiHdrRelock-%s.bmp", argv[2], lang_code((enum lang)lang));
		write_bmp(path);
		st.hdmi_color = COLOR_BT709;
		st.hdmi_hz = 60;
		ui_update(&st);
		settle();
		/* Software update, every state of the canvas board Update (Update-<state>-<lang>). */
		{
			static const struct {
				const char *name, *job, *avail;
				bool checking, failed, token, image, signed_, release;
				int pct;
			} ups[] = {
				{ "Current", "idle", "", false, false, false, false, false, false, 0 },
				{ "Checking", "idle", "", true, false, false, false, false, false, 0 },
				{ "NoImage", "idle", "0.3.0", false, false, false, false, false, false, 0 },
				{ "Downloading", "downloading", "0.3.0", false, false, false, true, true, true, 34 },
				{ "Verifying", "verifying", "0.3.0", false, false, false, true, true, true, 100 },
				{ "Unsigned", "ready", "0.3.0", false, false, false, true, false, true, 100 },
				{ "Restarting", "restarting", "0.3.0", false, false, false, true, true, true, 0 },
				{ "Installed", "installed", "0.3.0", false, false, false, true, true, false, 0 },
				{ "CheckFailed", "idle", "", false, true, false, false, false, false, 0 },
				{ "Token", "idle", "", false, true, true, false, false, false, 0 },
				{ "Failed", "error", "0.3.0", false, false, false, true, true, true, 0 },
			};
			struct update_view keep = wv.update;
			size_t k;

			for (k = 0; k < sizeof(ups) / sizeof(ups[0]); k++) {
				wv.update = keep;
				snprintf(wv.update.job, sizeof(wv.update.job), "%s", ups[k].job);
				snprintf(wv.update.available, sizeof(wv.update.available), "%s", ups[k].avail);
				snprintf(wv.update.job_version, sizeof(wv.update.job_version), "0.3.0");
				wv.update.checking = ups[k].checking;
				wv.update.check_failed = ups[k].failed;
				wv.update.needs_token = ups[k].token;
				wv.update.avail_image = ups[k].image;
				wv.update.avail_signed = wv.update.job_signed = ups[k].signed_;
				wv.update.job_release = ups[k].release;
				wv.update.pct = ups[k].pct;
				ui_wifi_update(&wv);
				ui_show(SCR_UPDATE);
				settle();
				snprintf(path, sizeof(path), "%s/Update%s-%s.bmp", argv[2], ups[k].name,
					 lang_code((enum lang)lang));
				write_bmp(path);
			}
			/* The last new version did not start: the service, under the quiet states. */
			wv.update = keep;
			snprintf(wv.update.trial_failed, sizeof(wv.update.trial_failed), "rm10-extras.service");
			snprintf(wv.update.job, sizeof(wv.update.job), "idle");
			wv.update.available[0] = '\0';
			ui_wifi_update(&wv);
			ui_show(SCR_UPDATE);
			settle();
			snprintf(path, sizeof(path), "%s/UpdateTrialFailed-%s.bmp", argv[2], lang_code((enum lang)lang));
			write_bmp(path);
			snprintf(wv.update.available, sizeof(wv.update.available), "0.3.0");
			wv.update.avail_image = true;
			ui_wifi_update(&wv);
			settle();
			snprintf(path, sizeof(path), "%s/UpdateTrialFailedAvail-%s.bmp", argv[2], lang_code((enum lang)lang));
			write_bmp(path);
			wv.update = keep;
			ui_wifi_update(&wv);
		}
		/* Web access, every state of the canvas board WebAccess (WebAccess<State>-<lang>); the first, the plain
		 * screen above, is idle. */
		{
			static const struct {
				const char *name;
				enum web_reset_state state;
				int pct;
				bool no_password;
			} was[] = {
				{ "WebAccessIdle", WR_IDLE, 0, false },
				{ "WebAccessNoPassword", WR_IDLE, 0, true },
				{ "WebAccessHolding", WR_HOLDING, 50, false },
				{ "WebAccessWorking", WR_WORKING, 0, false },
				{ "WebAccessDone", WR_DONE, 0, false },
				{ "WebAccessFailed", WR_FAILED, 0, false },
				{ "WebAccessUnchanged", WR_UNCHANGED, 0, false },
				{ "WebAccessPartial", WR_PARTIAL, 0, false },
			};
			size_t k;

			for (k = 0; k < sizeof(was) / sizeof(was[0]); k++) {
				web_access_sim(was[k].state, was[k].pct, was[k].no_password);
				ui_show(SCR_WEB_ACCESS);
				settle();
				snprintf(path, sizeof(path), "%s/%s-%s.bmp", argv[2], was[k].name, lang_code((enum lang)lang));
				write_bmp(path);
			}
			web_access_sim(WR_IDLE, 0, false);
		}
		/* Button recovery, every state of the canvas board ButtonRecovery (ButtonRecovery<State>-<lang>; the first,
		 * the plain screen above, is asking), then in front of the PIN pad. */
		{
			static const struct {
				const char *name;
				struct button_recovery_view v;
			} brs[] = {
				{ "ButtonRecoveryResetting", { .phase = BRP_RESETTING } },
				{ "ButtonRecoveryOpen", { .phase = BRP_OPEN } },
				{ "ButtonRecoveryAsking", { .phase = BRP_OPEN, .asking = 1 } },
				{ "ButtonRecoveryPressing", { .phase = BRP_OPEN, .asking = 1, .presses = 2 } },
				{ "ButtonRecoveryTwo", { .phase = BRP_OPEN, .asking = 2, .last = BRL_REFUSED, .reason = BRR_TWO } },
				{ "ButtonRecoveryCount", { .phase = BRP_OPEN, .last = BRL_REFUSED, .reason = BRR_COUNT } },
				{ "ButtonRecoveryConfirmed", { .phase = BRP_OPEN, .asking = 1, .presses = 3, .confirmed = true } },
			};
			size_t k;

			for (k = 0; k < sizeof(brs) / sizeof(brs[0]); k++) {
				struct button_recovery_view bv = brs[k].v;

				bv.has_until = bv.phase == BRP_OPEN;
				bv.until = boot_seconds() + 580.5;
				bv.last_at = boot_seconds() - 3;
				ui_show(SCR_MAIN);
				btnrec_update(&bv);
				settle();
				if (ui_current() != SCR_BUTTON_RECOVERY)
					(sim_failed = 1, fprintf(stderr, "sim: %s is not on the screen\n", brs[k].name));
				snprintf(path, sizeof(path), "%s/%s-%s.bmp", argv[2], brs[k].name, lang_code((enum lang)lang));
				write_bmp(path);
			}
			/* Open with no network to open: it says to connect first. */
			{
				struct button_recovery_view bv = { .phase = BRP_OPEN, .has_until = true,
								   .until = boot_seconds() + 580.5 };

				st.address[0] = '\0';
				ui_update(&st);
				ui_show(SCR_MAIN);
				btnrec_update(&bv);
				settle();
				snprintf(path, sizeof(path), "%s/ButtonRecoveryOpenNoNetwork-%s.bmp", argv[2], lang_code((enum lang)lang));
				write_bmp(path);
				snprintf(st.address, sizeof(st.address), "192.168.1.187");
				ui_update(&st);
			}
			/* Over the PIN pad, and gone with the window: back to the PIN pad. */
			{
				struct button_recovery_view bv = { .phase = BRP_OPEN, .has_until = true, .until = boot_seconds() + 580.5, .asking = 1 };

				ui_lock(true);
				ui_show(SCR_LOCK);
				btnrec_update(&bv);
				if (ui_current() != SCR_BUTTON_RECOVERY)
					(sim_failed = 1, fprintf(stderr, "sim: the button recovery is not over the PIN pad\n"));
				bv.phase = BRP_CLOSED;
				btnrec_update(&bv);
				if (ui_current() != SCR_LOCK)
					(sim_failed = 1, fprintf(stderr, "sim: the PIN pad did not come back\n"));
				ui_lock(false);
				ui_show(SCR_MAIN);
				btnrec_update(&bv);
				if (ui_current() != SCR_MAIN)
					(sim_failed = 1, fprintf(stderr, "sim: the button recovery left the home screen\n"));
			}
			/* Out of the way for the next pictures */
			ui_show(SCR_MAIN);
		}
		/* By phone, step 2: a phone joined. */
		wv.phone.phones = 1;
		ui_wifi_update(&wv);
		ui_show(SCR_PHONE);
		settle();
		snprintf(path, sizeof(path), "%s/PhoneStep2-%s.bmp", argv[2], lang_code((enum lang)lang));
		write_bmp(path);
		wv.phone.phones = 0;
		/* By phone, step 1 while the device's Wi-Fi starts, and when it failed. */
		wv.phone.on = false;
		ui_wifi_update(&wv);
		ui_show(SCR_PHONE);
		settle();
		snprintf(path, sizeof(path), "%s/PhoneStarting-%s.bmp", argv[2], lang_code((enum lang)lang));
		write_bmp(path);
		wv.phone.failed = true;
		ui_wifi_update(&wv);
		ui_show(SCR_PHONE);
		settle();
		snprintf(path, sizeof(path), "%s/PhoneFailed-%s.bmp", argv[2], lang_code((enum lang)lang));
		write_bmp(path);
		wv.phone.clash = true;
		ui_wifi_update(&wv);
		ui_show(SCR_PHONE);
		settle();
		snprintf(path, sizeof(path), "%s/PhoneClash-%s.bmp", argv[2], lang_code((enum lang)lang));
		write_bmp(path);
		wv.phone.clash = false;
		wv.phone.failed = false;
		wv.phone.on = true;
		ui_wifi_update(&wv);
		/* Network with the cable out. */
		wv.cable_carrier = false;
		wv.cable_ip[0] = 0;
		ui_wifi_update(&wv);
		ui_show(SCR_NETWORK);
		settle();
		snprintf(path, sizeof(path), "%s/NetworkNoCable-%s.bmp", argv[2], lang_code((enum lang)lang));
		write_bmp(path);
		/* Network with no address at all: the cable plugged without one, the saved Wi-Fi not found. */
		{
			struct wifi_view off = wv;

			off.cable_carrier = true;
			off.wifi_ip[0] = 0;
			off.wifi_ssid[0] = 0;
			network_wifi_update(&off);
			ui_show(SCR_NETWORK);
			settle();
			snprintf(path, sizeof(path), "%s/NetworkOffline-%s.bmp", argv[2], lang_code((enum lang)lang));
			write_bmp(path);
		}
		wv.cable_carrier = true;
		snprintf(wv.cable_ip, sizeof(wv.cable_ip), "192.168.1.50");
		ui_wifi_update(&wv);
		/* Factory reset at 3 s held, and erasing. */
		ui_show(SCR_RESET);
		reset_update(3200);
		settle();
		snprintf(path, sizeof(path), "%s/ResetHold-%s.bmp", argv[2], lang_code((enum lang)lang));
		write_bmp(path);
		reset_update(RESET_HOLD_MS);
		settle();
		snprintf(path, sizeof(path), "%s/ResetErasing-%s.bmp", argv[2], lang_code((enum lang)lang));
		write_bmp(path);
		reset_stuck();
		settle();
		snprintf(path, sizeof(path), "%s/ResetStuck-%s.bmp", argv[2], lang_code((enum lang)lang));
		write_bmp(path);
		reset_incomplete();
		settle();
		snprintf(path, sizeof(path), "%s/ResetIncomplete-%s.bmp", argv[2], lang_code((enum lang)lang));
		write_bmp(path);
		/* Waiting states: the Wi-Fi list searching, the serial switch reading and changing, the preview
		 * before its first frame. */
		{
			struct wifi_view w = wv;

			ui_show(SCR_WIFI);
			w.scanned = false;
			ui_wifi_update(&w);
			settle();
			snprintf(path, sizeof(path), "%s/WifiSearching-%s.bmp", argv[2], lang_code((enum lang)lang));
			write_bmp(path);
			ui_show(SCR_ACCESS);
			w = wv;
			w.serial.known = false;
			w.media.known = false;
			w.ssh.known = false;
			ui_wifi_update(&w);
			settle();
			snprintf(path, sizeof(path), "%s/SerialReading-%s.bmp", argv[2], lang_code((enum lang)lang));
			write_bmp(path);
			w.serial.known = true;
			w.serial.busy = true;
			w.media.known = true;
			w.media.busy = true;
			w.ssh.known = true;
			w.ssh.busy = true;
			ui_wifi_update(&w);
			settle();
			snprintf(path, sizeof(path), "%s/SerialChanging-%s.bmp", argv[2], lang_code((enum lang)lang));
			write_bmp(path);
			/* A media change that failed: the row says so and shows the real state. */
			w = wv;
			w.media.failed = true;
			ui_wifi_update(&w);
			settle();
			snprintf(path, sizeof(path), "%s/MediaFailed-%s.bmp", argv[2], lang_code((enum lang)lang));
			write_bmp(path);
			ui_wifi_update(&wv);
			sim_none = true;
			st.hdmi_signal = true;
			ui_update(&st);
			ui_show(SCR_MAIN);
			ui_show(SCR_HDMI_PREVIEW);
			for (i = 0; i < 3; i++)
				settle();
			snprintf(path, sizeof(path), "%s/PreviewWaiting-%s.bmp", argv[2], lang_code((enum lang)lang));
			write_bmp(path);
			sim_none = false;
		}
		/* Preview with an all-black picture: the screen is off. */
		sim_black = true;
		ui_show(SCR_MAIN);
		ui_show(SCR_HDMI_PREVIEW);
		for (i = 0; i < 6; i++)
			settle();
		snprintf(path, sizeof(path), "%s/HdmiPreviewBlank-%s.bmp", argv[2], lang_code((enum lang)lang));
		write_bmp(path);
		sim_black = false;
		/* Display scrolled to the end: time zone and PIN. */
		ui_show(SCR_DISPLAY);
		settle();
		lv_obj_scroll_to_y(lv_obj_get_child(lv_obj_get_child(lv_screen_active(), 1), 1), 1000, LV_ANIM_OFF);
		settle();
		snprintf(path, sizeof(path), "%s/DisplayEnd-%s.bmp", argv[2], lang_code((enum lang)lang));
		write_bmp(path);
		/* Display at the language row, with its flags. */
		lv_obj_scroll_to_y(lv_obj_get_child(lv_obj_get_child(lv_screen_active(), 1), 1), 95, LV_ANIM_OFF);
		settle();
		snprintf(path, sizeof(path), "%s/DisplayLang-%s.bmp", argv[2], lang_code((enum lang)lang));
		write_bmp(path);
		/* Time zone, a region open: tap America. */
		ui_show(SCR_TIMEZONE);
		settle();
		{
			lv_obj_t *list = lv_obj_get_child(lv_obj_get_child(lv_screen_active(), 1), 1);

			lv_obj_send_event(lv_obj_get_child(list, 0), LV_EVENT_CLICKED, NULL);
		}
		settle();
		snprintf(path, sizeof(path), "%s/TimeZoneCity-%s.bmp", argv[2], lang_code((enum lang)lang));
		write_bmp(path);
	}
	return sim_failed;
}
