/* Front screen app: shows the device's state on the panel and takes touches. */
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

#include "netsetup.h"
#include "mlpin.h"
#include "panel.h"
#include "preview.h"
#include "settings.h"
#include "wake.h"
#include "webreq.h"
#include "btnread.h"
#include "webreset.h"
#include "sources.h"
#include "ui.h"

#ifndef FONT_DIR
#define FONT_DIR "/usr/share/fonts"
#endif

#define SETTINGS "/userdata/system/screen/settings"
#define HOME_AFTER_MS 30000    /* back to the clock after half a minute */
#define OFFLINE_AFTER_MS 30000 /* No network, when the boot gets no address this long */

static struct state st;
static struct settings set = { .lang = LANG_EN, .brightness = BRIGHTNESS_DEFAULT, .sleep_s = SLEEP_DEFAULT };
static bool booted, asleep, code_shown, bl_ok = true;
static uint32_t started;

static uint32_t now_ms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint32_t)(ts.tv_sec * 1000 + ts.tv_nsec / 1000000);
}

static void restart(void)
{
	/* Only this command is allowed to the app's user (sudoers). */
	if (system("sudo -n /usr/bin/systemctl reboot") != 0)
		fprintf(stderr, "restart failed\n");
}

/* From Web access, after the hold. The unit runs as root and outside this service; --no-block returns at once
 * (the reset takes tens of seconds and stops the extras' sockets, which this app copes with). Only this command
 * is allowed to the app's user (sudoers). */
static bool web_reset_start(void)
{
	if (system("sudo -n /usr/bin/systemctl --no-block start rm10-web-reset.service") != 0) {
		fprintf(stderr, "web reset: could not start\n");
		return false;
	}
	return true;
}

static void fast(lv_timer_t *timer)
{
	struct wifi_view v;
	struct web_reset_view wr;
	struct button_recovery_view br;

	sources_poll_fast(&st);
	ui_update(&st);
	netsetup_get(&v);
	/* The web request is read here, once a second, from root's file (a stat; the file is read when it changes). */
	webreq_poll(&v.web);
	ui_wifi_update(&v);
	webreset_read(&wr);
	web_access_status(&wr);
	/* The button recovery's window: in front, over the PIN pad too, until it ends or the password is set. */
	btnread_read(&br);
	btnrec_update(&br);
	code_shown = v.setup_code[0] || webcode_active() || btnrec_active() || mlpair_active();
	/* A setup code, a web request or the button recovery lights the screen: someone at the web page needs to read it
	 * (or to unlock), or is at the device with the button. */
	if (code_shown && asleep) {
		asleep = false;
		panel_set_asleep(false);
		bl_ok = panel_backlight(set.brightness);
	} else if (!asleep && !bl_ok) {
		bl_ok = panel_backlight(set.brightness);
	}
	/* Online again (a cable, a network that came back): leave No network. */
	if (st.address[0] && ui_current() == SCR_OFFLINE)
		ui_show(SCR_MAIN);
}

static void rebuild(void *unused)
{
	ui_rebuild();
	display_set(&set);
}

/* Takes new settings: light now (unless the screen sleeps), the sleep time from the next touch on, and the
 * language by building the screens again. */
static void use_settings(const struct settings *s)
{
	bool relang = s->lang != i18n_get();

	set = *s;
	if (!asleep)
		bl_ok = panel_backlight(set.brightness);
	display_set(&set);
	/* The PIN removed from the web (a lost PIN): no PIN pad to wait at. */
	if (!settings_has_pin(&set) && ui_locked()) {
		ui_lock(false);
		ui_show(ui_home());
	}
	if (relang) {
		i18n_set(set.lang);
		/* Not from inside the touch that asked for it: the rebuild deletes the screen being touched. */
		if (ui_current() != SCR_COUNT)
			lv_async_call(rebuild, NULL);
	}
}

/* From the Display screen. The light follows the slider as it moves; the file is written on release. */
static bool display_change(const struct settings *s, bool save)
{
	use_settings(s);
	if (save && !settings_save(SETTINGS, &set)) {
		fprintf(stderr, "%s: could not save\n", SETTINGS);
		return false;
	}
	return true;
}

/* The settings file may change from outside (the web page, a shell): follow it. */
static void apply_settings(void)
{
	struct settings s;

	if (!settings_changed(SETTINGS))
		return;
	settings_load(SETTINGS, &s);
	use_settings(&s);
}

static void slow(lv_timer_t *timer)
{
	apply_settings();
	sources_poll_slow(&st);
	ui_update(&st);
	if (!booted && st.address[0] && st.video_ready && st.web_ready) {
		booted = true;
		if (ui_current() == SCR_BOOTING)
			ui_show(SCR_MAIN);
	}
	if (!booted && !st.address[0] && now_ms() - started > OFFLINE_AFTER_MS) {
		booted = true;
		if (ui_current() == SCR_BOOTING)
			ui_show(SCR_OFFLINE);
	}
}

/* factory-reset leaves this when a password or key would not erase (it restarts all the same). */
#define RESET_INCOMPLETE_FILE "/userdata/system/reset-incomplete"

/* The first seconds of each start say so, until a reset completes and removes the file. */
static bool watch_incomplete(void)
{
	static int marker = -1;
	static bool shown;
	bool due;

	if (marker < 0)
		marker = access(RESET_INCOMPLETE_FILE, R_OK) == 0;
	due = reset_incomplete_due(marker, now_ms() - started);
	if (due) {
		reset_incomplete();
		if (!shown)
			ui_show(SCR_RESET);
	} else if (shown) {
		ui_show(booted ? ui_home() : SCR_BOOTING);
	}
	shown = due;
	return due;
}

/* The reset button: the countdown shows while it is held; let go before 10 s, the screen goes home. Past
 * 10 s reset-button.service erases and restarts, and the screen stays on Erasing. If the device has not
 * restarted RESET_GIVE_UP_MS later, the reset is stuck: the screen says to power-cycle the device. */
static bool watch_reset(void)
{
	static bool showing, erasing, stuck;
	static uint32_t erasing_since;
	uint32_t held = panel_reset_held_ms();

	/* A short press is one the button recovery counts: the factory reset's warning must not hide the counters. */
	if (!reset_held_shown(held, btnrec_active()))
		held = 0;

	if (erasing) {
		if (!stuck && reset_gave_up(now_ms() - erasing_since)) {
			stuck = true;
			reset_stuck();
		}
		return true;
	}
	if (held) {
		if (asleep || !showing) {
			asleep = false;
			panel_set_asleep(false);
			bl_ok = panel_backlight(set.brightness);
		}
		showing = true;
		erasing = held >= RESET_HOLD_MS;
		if (erasing)
			erasing_since = now_ms();
		reset_update(held);
		ui_show(SCR_RESET);
		return true;
	}
	if (showing) {
		showing = false;
		ui_show(ui_home());
	}
	return watch_incomplete();
}

static void idle(lv_timer_t *timer)
{
	uint32_t idle_ms = panel_idle_ms();
	enum screen_id home, cur;

	if (watch_reset())
		return;

	if (panel_woke()) {
		asleep = false;
		bl_ok = panel_backlight(set.brightness);
	}
	if (!booted)
		return;
	home = ui_home();
	cur = ui_current();
	/* Setup screens stay while a join runs or its result shows. */
	if (idle_ms > HOME_AFTER_MS && cur != home && cur != SCR_ERROR && cur != SCR_JOINING &&
	    !(cur == SCR_ML_PAIR && mlpair_active()) &&
	    !(cur == SCR_WEB_ACCESS && web_access_busy()))
		ui_show(home);
	if (!asleep && set.sleep_s && idle_ms > (uint32_t)set.sleep_s * 1000 && cur != SCR_SETUP_CODE &&
	    cur != SCR_PHONE && !code_shown &&
	    !(cur == SCR_ML_PAIR && mlpair_active()) &&
	    !(cur == SCR_WEB_ACCESS && web_access_busy())) {
		asleep = true;
		/* With a PIN, the screen asks for it when it wakes. */
		lock_engage();
		panel_set_asleep(true);
		bl_ok = panel_backlight(0);
	}
}

int main(void)
{
	lv_init();
	lv_tick_set_cb(now_ms);
	if (!panel_display("/dev/fb0"))
		return 1;
	panel_touch();
	if (!ui_load_fonts(FONT_DIR))
		return 1;
	ui_restart_cb = restart;
	ui_web_reset_ops.start = web_reset_start;
	ui_wifi_ops.scan = netsetup_scan;
	ui_wifi_ops.connect = netsetup_connect;
	ui_wifi_ops.join_saved = netsetup_join_saved;
	started = now_ms();
	netsetup_start();
	ui_preview_ops.want = preview_want;
	ui_preview_ops.take = preview_take;
	ui_preview_ops.wake = wake_send;
	ui_tz_ops.want_zones = netsetup_want_zones;
	ui_tz_ops.zones = netsetup_zones;
	ui_tz_ops.set = netsetup_timezone;
	preview_init();
	ui_display_ops.change = display_change;
	ui_access_ops.set_serial = netsetup_serial;
	ui_access_ops.set_media = netsetup_media;
	ui_access_ops.set_ssh = netsetup_ssh;
	ui_phone_ops.set = netsetup_phone;
	ui_web_ops.refuse = webreq_refuse;
	ui_web_ops.used = webreq_used;
	ui_ml_ops.submit_pin = mlpin_submit;
	ui_ml_ops.clear_pin = mlpin_clear;
	ui_update_ops.check = netsetup_update_check;
	ui_update_ops.apply = netsetup_update_apply;
	ui_update_ops.cancel = netsetup_update_cancel;

	apply_settings();
	sources_init(&st);
	sources_poll_fast(&st);
	ui_init(SCR_BOOTING);
	display_set(&set);
	/* With a PIN, the screen starts locked: the boot shows, then the PIN pad. */
	if (settings_has_pin(&set))
		ui_lock(true);
	slow(NULL);
	bl_ok = panel_backlight(set.brightness);

	lv_timer_create(fast, 1000, NULL);
	lv_timer_create(slow, 3000, NULL);
	lv_timer_create(idle, 200, NULL);
	for (;;) {
		uint32_t wait;

		hdmi_tick();
		wait = lv_timer_handler();

		usleep((wait > 20 ? 20 : wait) * 1000);
	}
}
