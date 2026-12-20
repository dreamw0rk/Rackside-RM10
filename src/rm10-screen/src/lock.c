/* Lock: the PIN pad of the canvas board Lock. It asks for the PIN when the screen wakes (main.c locks on
 * sleep) and before anything else; it also sets a new PIN, typed twice, from Display or the Lock tile. */
#include <stdio.h>
#include <string.h>

#include "icons.h"
#include "ui.h"

/* The failures are kept in this file (the tries and the waits survive a restart, so cutting the power gives
 * nothing back). There is no clock to trust at boot: after a restart the last wait starts again from there. */
#define LOCKOUT "/userdata/system/screen/lockout"

static enum { M_UNLOCK, M_NEW, M_REPEAT } mode;
static bool setting;       /* setting a new PIN, not unlocking */
static enum screen_id back;
static char typed[PIN_LEN + 1], first[PIN_LEN + 1];
static struct lockout lo;  /* wrong PINs in this round, and waits since the last right PIN */
static bool save_failed;   /* the failures could not be written: no more tries until they can */
static uint32_t wait_until;
static enum text note;     /* T_COUNT: the mode's title */
static bool web_note, ml_note;  /* lines about a web request or Moonlight pairing */

static struct {
	lv_obj_t *icon_box, *title, *dots[PIN_LEN], *note, *forgot;
} lk;

static void clear(char *s)
{
	memset(s, 0, PIN_LEN + 1);
}

/* The failures go to disk before the next try; false (and a line in the log) when they cannot. */
static bool persist(void)
{
	save_failed = !lockout_save(LOCKOUT, &lo);
	if (save_failed)
		fprintf(stderr, "%s: could not save\n", LOCKOUT);
	return !save_failed;
}

static void arm(unsigned ms)
{
	wait_until = lv_tick_get() + ms;
	if (!wait_until)
		wait_until = 1;
}

static bool waiting(void)
{
	return wait_until && (int32_t)(wait_until - lv_tick_get()) > 0;
}

static void refresh(void)
{
	static const enum text titles[] = { [M_UNLOCK] = T_ENTER_PIN, [M_NEW] = T_NEW_PIN, [M_REPEAT] = T_REPEAT_PIN };
	char buf[48];
	size_t n = strlen(typed);
	int i;

	if (!lk.title)
		return;
	if (waiting())
		snprintf(buf, sizeof(buf), tx(T_WAIT_S), (int)((wait_until - lv_tick_get() + 999) / 1000));
	else
		snprintf(buf, sizeof(buf), "%s", tx(note != T_COUNT ? note : titles[mode]));
	lv_label_set_text(lk.title, buf);
	lv_obj_set_style_text_color(lk.title, lv_color_hex(note != T_COUNT || waiting() ? C_RED : C_INK), 0);
	for (i = 0; i < PIN_LEN; i++) {
		lv_obj_set_style_bg_opa(lk.dots[i], (size_t)i < n ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
		lv_obj_set_style_border_color(lk.dots[i], lv_color_hex((size_t)i < n ? C_AMBER : 0x4A4640), 0);
	}
	/* In set mode the lock becomes a way back (the board covers only unlocking). */
	lv_obj_set_hidden(lk.forgot, setting);      /* a new PIN is typed by someone who is in */
	/* The column has no room for the lock, the link and a web request's line (in Portuguese it takes three lines):
	 * the lock, which only decorates, gives way. In set mode it is the way back, and stays. */
	lv_obj_set_hidden(lk.icon_box, (web_note || ml_note) && !setting);
	lv_obj_clean(lk.icon_box);
	icon_create(lk.icon_box, setting ? ICON_BACK : ICON_LOCK, 28, setting ? C_INK : C_MUTED, 2);
	lv_obj_set_clickable(lk.icon_box, setting);
}

static void finish_setting(enum screen_id to)
{
	setting = false;
	mode = M_UNLOCK;
	clear(typed);
	clear(first);
	ui_show(to);
}

static void ok(void)
{
	struct settings s, old;

	if (strlen(typed) != PIN_LEN || waiting())
		return;
	switch (mode) {
	case M_UNLOCK:
		/* A failure that cannot be kept could be had again by cutting the power: no try until it can. */
		if (save_failed && !persist()) {
			note = T_PIN_NOT_SAVED;
			break;
		}
		if (settings_pin_ok(ui_settings(), typed)) {
			memset(&lo, 0, sizeof(lo));
			wait_until = 0;
			persist();
			clear(typed);
			ui_lock(false);
			ui_show(ui_home());
			return;
		}
		note = T_WRONG_PIN;
		if (++lo.wrong >= LOCKOUT_TRIES) {
			lo.wrong = 0;
			if (lo.waits < LOCKOUT_WAITS_MAX)
				lo.waits++;
			lo.pending = 1;
			arm(lockout_wait_ms(lo.waits - 1));
		}
		persist();
		break;
	case M_NEW:
		memcpy(first, typed, sizeof(first));
		mode = M_REPEAT;
		break;
	case M_REPEAT:
		if (strcmp(first, typed)) {
			note = T_PIN_MISMATCH;
			mode = M_NEW;
			break;
		}
		old = *ui_settings();
		s = old;
		/* A PIN that is not on disk would be gone at the next start: say so, and keep the state before. */
		if (!settings_set_pin(&s, typed) || !ui_settings_change(&s, true)) {
			ui_settings_change(&old, false);
			note = T_PIN_NOT_SAVED;
			mode = M_NEW;
			break;
		}
		/* A new PIN starts with no failures. */
		memset(&lo, 0, sizeof(lo));
		wait_until = 0;
		persist();
		finish_setting(back);
		return;
	}
	clear(typed);
	refresh();
}

static void key(lv_event_t *e)
{
	intptr_t k = (intptr_t)lv_event_get_user_data(e);
	size_t n = strlen(typed);

	if (waiting())
		return;
	note = T_COUNT;
	if (k == 'D') {
		if (n)
			typed[n - 1] = '\0';
	} else if (k == 'K') {
		ok();
		return;
	} else if (n < PIN_LEN) {
		typed[n] = (char)k;
	}
	refresh();
}

static void tapped_back(lv_event_t *e)
{
	if (setting)
		finish_setting(back);
}

static void tick(lv_timer_t *t)
{
	if (wait_until && ui_current() == SCR_LOCK)
		refresh();
	if (wait_until && !waiting()) {
		wait_until = 0;
		/* Served: a restart now does not make it wait again. */
		if (lo.pending) {
			lo.pending = 0;
			persist();
		}
	}
}

/* Showing the screen: the Lock tile locks when there is a PIN and sets one when there is not. */
static void loading(lv_event_t *e)
{
	struct settings s;

	if (lv_event_get_code(e) == LV_EVENT_SCREEN_UNLOAD_START) {
		if (setting) {
			setting = false;
			mode = M_UNLOCK;
		}
		clear(first);
		clear(typed);
		return;
	}
	s = *ui_settings();
	if (!ui_locked() && !setting) {
		if (settings_has_pin(&s)) {
			mode = M_UNLOCK;
			ui_lock(true);
		} else {
			setting = true;
			mode = M_NEW;
			back = SCR_PANEL;
		}
	}
	note = T_COUNT;
	clear(typed);
	refresh();
}

void lock_new_pin(enum screen_id back_to)
{
	setting = true;
	mode = M_NEW;
	back = back_to;
	note = T_COUNT;
	clear(typed);
	clear(first);
	ui_show(SCR_LOCK);
	refresh();
}

static void sync_lock_note(void)
{
	if (!lk.note)
		return;
	lv_label_set_text(lk.note, tx(web_note ? T_WEB_LOCKED_NOTE : T_ML_PAIR_LOCKED));
	lv_obj_set_hidden(lk.note, !(web_note || ml_note));
}

void lock_web_note(bool on)
{
	bool changed = web_note != on;

	web_note = on;
	sync_lock_note();
	if (changed)
		refresh();
}

void lock_ml_note(bool on)
{
	bool changed = ml_note != on;

	ml_note = on;
	sync_lock_note();
	if (changed)
		refresh();
}

void lock_engage(void)
{
	if (!settings_has_pin(ui_settings()))
		return;
	setting = false;
	mode = M_UNLOCK;
	note = T_COUNT;
	clear(typed);
	ui_lock(true);
	ui_show(SCR_LOCK);
	refresh();
}

static lv_obj_t *pad_key(lv_obj_t *grid, int col, int row, const char *text, intptr_t k)
{
	lv_obj_t *b = ui_box(grid), *l;
	bool okk = k == 'K', del = k == 'D';

	lv_obj_set_grid_cell(b, LV_GRID_ALIGN_STRETCH, col, 1, LV_GRID_ALIGN_STRETCH, row, 1);
	lv_obj_set_style_radius(b, 10, 0);
	lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
	lv_obj_set_style_bg_color(b, lv_color_hex(okk ? C_AMBER : del ? C_SELECTED : C_CARD), 0);
	lv_obj_set_style_border_width(b, 1, 0);
	lv_obj_set_style_border_color(b, lv_color_hex(okk ? C_AMBER : C_EDGE), 0);
	lv_obj_set_style_bg_color(b, lv_color_hex(okk ? 0xFFB940 : 0x22201E), LV_STATE_PRESSED);
	lv_obj_set_clickable(b, true);
	lv_obj_add_event_cb(b, key, LV_EVENT_CLICKED, (void *)k);
	l = ui_label(b, okk ? fonts.action : del ? fonts.key : fonts.pin, okk ? C_ON_AMBER : C_INK, 0, text);
	lv_obj_center(l);
	return b;
}

void lock_build(void)
{
	static int32_t cols[] = { LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_FR(1),
				  LV_GRID_FR(1), LV_GRID_TEMPLATE_LAST };
	static int32_t rows[] = { LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_TEMPLATE_LAST };
	static const char digits[] = "1234567890";
	static lv_timer_t *timer;
	static bool built;
	lv_obj_t *scr = ui_screen(), *left, *dots, *grid;
	char d[2] = "";
	int i;

	lv_obj_set_style_pad_all(scr, 6, 0);
	ui_row(scr, 6);
	lv_obj_set_flex_align(scr, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

	left = ui_box(scr);
	lv_obj_set_size(left, 118, LV_PCT(100));
	ui_column(left, 10);
	lv_obj_set_flex_align(left, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	lk.icon_box = ui_box(left);
	lv_obj_set_size(lk.icon_box, 44, 36);
	lv_obj_set_style_radius(lk.icon_box, 8, 0);
	lv_obj_set_style_bg_color(lk.icon_box, lv_color_hex(0x22201E), LV_STATE_PRESSED);
	lv_obj_set_style_bg_opa(lk.icon_box, LV_OPA_COVER, LV_STATE_PRESSED);
	lv_obj_set_layout(lk.icon_box, LV_LAYOUT_FLEX);
	lv_obj_set_flex_align(lk.icon_box, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	lv_obj_add_event_cb(lk.icon_box, tapped_back, LV_EVENT_CLICKED, NULL);
	lk.title = ui_label(left, fonts.pin_title, C_INK, 0, "");
	lv_obj_set_width(lk.title, 118);
	lv_obj_set_style_text_align(lk.title, LV_TEXT_ALIGN_CENTER, 0);
	lv_label_set_long_mode(lk.title, LV_LABEL_LONG_MODE_WRAP);
	dots = ui_box(left);
	ui_row(dots, 10);
	for (i = 0; i < PIN_LEN; i++) {
		lk.dots[i] = ui_box(dots);
		lv_obj_set_size(lk.dots[i], 12, 12);
		lv_obj_set_style_radius(lk.dots[i], 6, 0);
		lv_obj_set_style_border_width(lk.dots[i], 2, 0);
		lv_obj_set_style_bg_color(lk.dots[i], lv_color_hex(C_AMBER), 0);
	}

	/* The way for the person who forgot the PIN (Forgot PIN: the two ways back in; it shows no secret). */
	lk.forgot = ui_box(left);
	lv_obj_set_size(lk.forgot, LV_SIZE_CONTENT, 36);
	lv_obj_set_style_pad_hor(lk.forgot, 8, 0);
	lv_obj_set_style_radius(lk.forgot, 8, 0);
	ui_pressable(lk.forgot);
	lv_obj_set_style_bg_opa(lk.forgot, LV_OPA_COVER, LV_STATE_PRESSED);
	ui_row(lk.forgot, 0);
	lv_obj_set_clickable(lk.forgot, true);
	ui_go_on_click(lk.forgot, SCR_FORGOT_PIN);
	ui_label(lk.forgot, fonts.body13, C_MUTED, 0, tx(T_FORGOT_PIN_LINK));
	lv_obj_set_style_text_decor(lv_obj_get_child(lk.forgot, 0), LV_TEXT_DECOR_UNDERLINE, 0);

	/* A web request waits: the code itself stays hidden until the PIN is typed. */
	lk.note = ui_label(left, fonts.small, C_AMBER, 0, tx(T_WEB_LOCKED_NOTE));
	lv_obj_set_width(lk.note, 118);
	lv_obj_set_style_text_align(lk.note, LV_TEXT_ALIGN_CENTER, 0);
	lv_label_set_long_mode(lk.note, LV_LABEL_LONG_MODE_WRAP);
	lv_obj_set_hidden(lk.note, !(web_note || ml_note));   /* built again (a language change) with a request waiting */
	if (ml_note && !web_note)
		lv_label_set_text(lk.note, tx(T_ML_PAIR_LOCKED));

	grid = ui_box(scr);
	lv_obj_set_height(grid, LV_PCT(100));
	lv_obj_set_flex_grow(grid, 1);
	lv_obj_set_style_pad_row(grid, 6, 0);
	lv_obj_set_style_pad_column(grid, 6, 0);
	lv_obj_set_grid_dsc_array(grid, cols, rows);
	lv_obj_set_layout(grid, LV_LAYOUT_GRID);
	for (i = 0; i < 10; i++) {
		d[0] = digits[i];
		pad_key(grid, i % 6, i / 6, d, digits[i]);
	}
	pad_key(grid, 4, 1, "⌫", 'D');
	pad_key(grid, 5, 1, "OK", 'K');

	lv_obj_add_event_cb(scr, loading, LV_EVENT_SCREEN_LOAD_START, NULL);
	lv_obj_add_event_cb(scr, loading, LV_EVENT_SCREEN_UNLOAD_START, NULL);
	if (!built) {
		built = true;
		lockout_load(LOCKOUT, &lo);
		if (lo.pending && lo.waits && settings_has_pin(ui_settings()))
			arm(lockout_wait_ms(lo.waits - 1));
	}
	if (!timer)
		timer = lv_timer_create(tick, 500, NULL);
	refresh();
	ui_register(SCR_LOCK, scr);
}
