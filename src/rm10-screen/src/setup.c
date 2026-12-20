/*
 * Network setup screens: No network, the Wi-Fi list, the keyboard, and joining. Layout follows the
 * design canvas boards Offline, Wifi, Keyboard, Joining, JoinFailed and SetupDone.
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "icons.h"
#include "ui.h"

struct ui_wifi_ops ui_wifi_ops;

static struct state last;            /* the device state, for the address and the cable */
static struct wifi_view wv;          /* the setup's state */
static bool waiting;                 /* a join this screen started is running */
static struct wifi_net chosen;       /* the network being joined */
static bool by_phone;                /* that join came from the page of the setup by phone */

/* ---- shared pieces ---- */

static lv_obj_t *rack_screen(lv_obj_t **content)
{
	lv_obj_t *scr = ui_screen(), *c;

	ui_row(scr, 0);
	lv_obj_set_flex_align(scr, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
	ui_ear(scr, LV_BORDER_SIDE_RIGHT);
	c = ui_box(scr);
	lv_obj_set_height(c, SCREEN_H);
	lv_obj_set_flex_grow(c, 1);
	lv_obj_set_style_pad_top(c, 10, 0);
	lv_obj_set_style_pad_bottom(c, 12, 0);
	lv_obj_set_style_pad_hor(c, 14, 0);
	ui_ear(scr, LV_BORDER_SIDE_LEFT);
	*content = c;
	return scr;
}

lv_obj_t *net_tag_row(lv_obj_t *parent, enum led led, const char *text, lv_obj_t **led_out)
{
	lv_obj_t *row = ui_box(parent), *l;

	ui_row(row, 8);
	l = ui_led(row, led);
	if (led_out)
		*led_out = l;
	ui_label(row, fonts.label, C_MUTED, 2, text);
	return row;
}

lv_obj_t *net_paragraph(lv_obj_t *parent, const char *text)
{
	lv_obj_t *p = ui_label(parent, fonts.body15, C_MUTED, 0, text);

	lv_obj_set_width(p, LV_PCT(100));
	lv_label_set_long_mode(p, LV_LABEL_LONG_MODE_WRAP);
	return p;
}

lv_obj_t *net_button(lv_obj_t *parent, bool primary, enum icon icon, int icon_size, const char *text)
{
	lv_obj_t *b = ui_box(parent);
	uint32_t ink = primary ? C_ON_AMBER : C_INK;

	lv_obj_set_style_radius(b, 10, 0);
	lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
	lv_obj_set_style_bg_color(b, lv_color_hex(primary ? C_AMBER : C_CARD), 0);
	lv_obj_set_style_bg_color(b, lv_color_hex(primary ? 0xFFC35C : 0x22201E), LV_STATE_PRESSED);
	if (!primary) {
		lv_obj_set_style_border_color(b, lv_color_hex(C_LINE), 0);
		lv_obj_set_style_border_width(b, 1, 0);
	}
	ui_column(b, 4);
	lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	lv_obj_set_clickable(b, true);
	if (icon != ICON_COUNT)
		icon_create(b, icon, icon_size, ink, 2.2f);
	ui_label(b, fonts.action, ink, 0, text);
	return b;
}


enum screen_id ui_home(void)
{
	if (btnrec_shown())
		return SCR_BUTTON_RECOVERY;
	if (wv.setup_code[0])
		return SCR_SETUP_CODE;
	if (webcode_home())
		return SCR_WEB_CODE;
	if (mlpair_home())
		return SCR_ML_PAIR;
	return last.address[0] ? SCR_MAIN : SCR_OFFLINE;
}

/* ---- No network ---- */

static struct {
	lv_obj_t *cable_led, *cable, *wifi_led, *wifi;
} of;

static void open_phone(lv_event_t *e)
{
	phone_open((enum screen_id)(intptr_t)lv_event_get_user_data(e));
}

static void build_offline(void)
{
	static int32_t cols[] = { LV_GRID_CONTENT, LV_GRID_FR(1), LV_GRID_TEMPLATE_LAST };
	static int32_t rows[] = { LV_GRID_CONTENT, LV_GRID_CONTENT, LV_GRID_TEMPLATE_LAST };
	lv_obj_t *content, *scr = rack_screen(&content), *left, *grid, *right, *b, *v;

	ui_row(content, 14);
	lv_obj_set_flex_align(content, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);

	left = ui_box(content);
	lv_obj_set_height(left, LV_PCT(100));
	lv_obj_set_flex_grow(left, 1);
	ui_column(left, 6);
	net_tag_row(left, LED_RED, tx(T_OFFLINE), NULL);
	ui_label(left, fonts.title, C_INK, 0, tx(T_NO_NETWORK));
	net_paragraph(left, tx(T_OFFLINE_HINT));
	lv_obj_set_flex_grow(ui_box(left), 1);
	grid = ui_box(left);
	lv_obj_set_width(grid, LV_PCT(100));
	lv_obj_set_style_pad_row(grid, 4, 0);
	lv_obj_set_style_pad_column(grid, 10, 0);
	lv_obj_set_grid_dsc_array(grid, cols, rows);
	lv_obj_set_layout(grid, LV_LAYOUT_GRID);
	lv_obj_set_grid_cell(ui_label(grid, fonts.label, C_DIM, 2, tx(T_CABLE)), LV_GRID_ALIGN_START, 0, 1,
			     LV_GRID_ALIGN_CENTER, 0, 1);
	lv_obj_set_grid_cell(ui_label(grid, fonts.label, C_DIM, 2, "WI-FI"), LV_GRID_ALIGN_START, 0, 1,
			     LV_GRID_ALIGN_CENTER, 1, 1);
	v = ui_box(grid);
	lv_obj_set_grid_cell(v, LV_GRID_ALIGN_STRETCH, 1, 1, LV_GRID_ALIGN_CENTER, 0, 1);
	ui_row(v, 7);
	of.cable_led = ui_led(v, LED_OFF);
	of.cable = ui_label(v, fonts.mono14, C_SOFT, 0, "");
	v = ui_box(grid);
	lv_obj_set_grid_cell(v, LV_GRID_ALIGN_STRETCH, 1, 1, LV_GRID_ALIGN_CENTER, 1, 1);
	ui_row(v, 7);
	of.wifi_led = ui_led(v, LED_AMBER);
	of.wifi = ui_label(v, fonts.mono14, C_SOFT, 0, "");
	lv_obj_set_flex_grow(of.wifi, 1);
	lv_label_set_long_mode(of.wifi, LV_LABEL_LONG_MODE_DOTS);

	right = ui_box(content);
	lv_obj_set_size(right, 132, LV_PCT(100));
	ui_column(right, 6);
	b = net_button(right, true, ICON_WIFI, 24, tx(T_MANUAL));
	lv_obj_set_width(b, LV_PCT(100));
	lv_obj_set_flex_grow(b, 1);
	ui_go_on_click(b, SCR_WIFI);
	b = net_button(right, false, ICON_PHONE, 22, tx(T_BY_PHONE));
	lv_obj_set_width(b, LV_PCT(100));
	lv_obj_set_flex_grow(b, 1);
	lv_obj_add_event_cb(b, open_phone, LV_EVENT_CLICKED, (void *)(intptr_t)SCR_OFFLINE);

	ui_register(SCR_OFFLINE, scr);
}

static void update_offline(void)
{
	char name[40], buf[64];

	ui_led_set(of.cable_led, wv.cable_carrier ? LED_AMBER : LED_OFF);
	lv_label_set_text(of.cable, tx(wv.cable_carrier ? T_PLUGGED : T_UNPLUGGED));
	if (wv.first_saved[0]) {
		upper_copy(name, sizeof(name), wv.first_saved);
		snprintf(buf, sizeof(buf), tx(T_NOT_FOUND), name);
		ui_led_set(of.wifi_led, LED_AMBER);
	} else {
		snprintf(buf, sizeof(buf), "%s", tx(T_NOT_SET_UP));
		ui_led_set(of.wifi_led, LED_OFF);
	}
	lv_label_set_text(of.wifi, buf);
}

/* ---- Wi-Fi list ---- */

static struct {
	lv_obj_t *list, *message;
	struct wifi_net shown[WIFI_MAX];
	int shown_count;
	bool shown_scanned;
} wl;

/* Back goes to the screen that opened the list (Network), else to the menu, or to No network when the
 * device has none. */
static enum screen_id wifi_back = SCR_COUNT;

void setup_open_wifi(enum screen_id back)
{
	wifi_back = back;
	ui_show(SCR_WIFI);
}

static void back_from_wifi(lv_event_t *e)
{
	enum screen_id to = wifi_back;

	wifi_back = SCR_COUNT;
	if (!last.address[0])
		to = SCR_OFFLINE;
	ui_show(to != SCR_COUNT ? to : SCR_PANEL);
}

static lv_obj_t *bars_icon(lv_obj_t *parent, int bars)
{
	static const int h[4] = { 4, 7, 10, 14 };
	lv_obj_t *box = ui_box(parent);
	int i;

	lv_obj_set_size(box, 22, 18);
	ui_row(box, 2);
	lv_obj_set_flex_align(box, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
	for (i = 0; i < 4; i++) {
		lv_obj_t *b = ui_box(box);

		lv_obj_set_size(b, 3, h[i]);
		lv_obj_set_style_radius(b, 1, 0);
		lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
		lv_obj_set_style_bg_color(b, lv_color_hex(i < bars ? C_INK : 0x4A4640), 0);
	}
	return box;
}

static void pick(lv_event_t *e)
{
	int i = (int)(intptr_t)lv_event_get_user_data(e);
	const struct wifi_net *n = &wl.shown[i];

	if (n->current || n->sec == SEC_OTHER)
		return;
	chosen = *n;
	if (n->saved && n->saved_id >= 0) {
		if (ui_wifi_ops.join_saved)
			ui_wifi_ops.join_saved(n->saved_id, n->ssid);
	} else if (n->sec == SEC_OPEN) {
		if (ui_wifi_ops.connect)
			ui_wifi_ops.connect(n->ssid, "");
	} else {
		ui_show(SCR_KEYBOARD);
		return;
	}
	waiting = true;
	by_phone = false;
	ui_show(SCR_JOINING);
}

static void fill_list(void)
{
	int i;

	lv_obj_clean(wl.list);
	wl.message = NULL;
	if (!wv.scanned) {
		/* Searching: a spinner and the word in the middle of the empty list (canvas board Wifi, searching). */
		lv_obj_t *box = ui_box(wl.list);

		lv_obj_set_size(box, LV_PCT(100), LV_PCT(100));
		ui_column(box, 8);
		lv_obj_set_flex_align(box, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
		ui_spinner(box, 28, 3);
		wl.message = ui_label(box, fonts.body15, C_MUTED, 0, tx(T_SEARCHING));
		return;
	}
	if (wv.scan_failed || wv.count == 0) {
		wl.message = ui_label(wl.list, fonts.body15, C_MUTED, 0,
				      tx(wv.scan_failed ? T_SCAN_FAILED : T_NONE_FOUND));
		lv_obj_set_width(wl.message, LV_PCT(100));
		lv_label_set_long_mode(wl.message, LV_LABEL_LONG_MODE_WRAP);
		return;
	}
	for (i = 0; i < wv.count; i++) {
		const struct wifi_net *n = &wv.nets[i];
		lv_obj_t *row = ui_card(wl.list), *text, *l;
		enum text note;

		lv_obj_set_size(row, LV_PCT(100), 54);
		lv_obj_set_style_pad_hor(row, 12, 0);
		ui_row(row, 12);
		ui_pressable(row);
		if (n->current) {
			lv_obj_set_style_bg_color(row, lv_color_hex(C_SELECTED), 0);
			lv_obj_set_style_border_color(row, lv_color_hex(C_AMBER), 0);
			lv_obj_set_style_border_width(row, 2, 0);
		}
		bars_icon(row, signal_bars_percent(n->signal));
		text = ui_box(row);
		lv_obj_set_flex_grow(text, 1);
		ui_column(text, 0);
		l = ui_label(text, fonts.body17, C_INK, 0, n->ssid);
		lv_obj_set_width(l, LV_PCT(100));
		lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
		note = n->current ? T_NOTE_CONNECTED
		       : n->sec == SEC_OTHER ? T_NOTE_UNSUPPORTED
		       : n->saved ? T_NOTE_SAVED
		       : n->sec == SEC_OPEN ? T_NOTE_OPEN
		       : T_NOTE_PASSWORD;
		l = ui_label(text, fonts.body14, n->current ? C_AMBER : C_MUTED, 0, tx(note));
		lv_obj_set_width(l, LV_PCT(100));
		lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
		lv_obj_set_clickable(row, true);
		lv_obj_add_event_cb(row, pick, LV_EVENT_CLICKED, (void *)(intptr_t)i);
	}
}

static void wifi_shown(lv_event_t *e)
{
	if (ui_wifi_ops.scan && !wv.scanning)
		ui_wifi_ops.scan();
	/* Show "Searching" until the new scan lands. */
	wv.scanned = false;
	wl.shown_scanned = true;
	wl.shown_count = -1;
	lv_obj_scroll_to_y(wl.list, 0, LV_ANIM_OFF);
}

static void build_wifi(void)
{
	lv_obj_t *scr, *content, *head, *phone;

	content = ui_back_screen(&scr, SCR_COUNT);
	lv_obj_add_event_cb(lv_obj_get_child(scr, 0), back_from_wifi, LV_EVENT_CLICKED, NULL);
	lv_obj_set_style_pad_bottom(content, 0, 0);
	ui_column(content, 8);

	head = ui_box(content);
	lv_obj_set_width(head, LV_PCT(100));
	ui_row(head, 10);
	lv_obj_set_flex_align(head, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	ui_label(head, fonts.title, C_INK, 0, tx(T_WIFI_TITLE));
	phone = ui_card(head);
	lv_obj_set_height(phone, 32);
	lv_obj_set_style_radius(phone, 8, 0);
	lv_obj_set_style_border_color(phone, lv_color_hex(C_LINE), 0);
	lv_obj_set_style_pad_hor(phone, 10, 0);
	ui_row(phone, 6);
	ui_pressable(phone);
	lv_obj_set_clickable(phone, true);
	icon_create(phone, ICON_PHONE, 16, C_INK, 2);
	ui_label(phone, fonts.label, C_INK, 1, tx(T_BY_PHONE_TAG));
	lv_obj_add_event_cb(phone, open_phone, LV_EVENT_CLICKED, (void *)(intptr_t)SCR_WIFI);

	wl.list = ui_box(content);
	lv_obj_set_width(wl.list, LV_PCT(100));
	lv_obj_set_flex_grow(wl.list, 1);
	lv_obj_set_scrollable(wl.list, true);
	lv_obj_set_scroll_dir(wl.list, LV_DIR_VER);
	lv_obj_set_scrollbar_mode(wl.list, LV_SCROLLBAR_MODE_OFF);
	lv_obj_set_style_pad_bottom(wl.list, 10, 0);
	ui_column(wl.list, 6);

	lv_obj_add_event_cb(scr, wifi_shown, LV_EVENT_SCREEN_LOAD_START, NULL);
	ui_register(SCR_WIFI, scr);
}

static void update_wifi(void)
{
	bool same = wl.shown_scanned == wv.scanned && wl.shown_count == wv.count &&
		    !memcmp(wl.shown, wv.nets, sizeof(wv.nets[0]) * (size_t)wv.count);

	if (same)
		return;
	fill_list();
	memcpy(wl.shown, wv.nets, sizeof(wl.shown));
	wl.shown_count = wv.count;
	wl.shown_scanned = wv.scanned;
}

/* ---- Keyboard ---- */

#define KEYS 30

enum layer { LAYER_ABC, LAYER_NUM, LAYER_SYM };

static struct {
	lv_obj_t *text, *join, *join_label, *keys[KEYS], *key_labels[KEYS];
	char password[64];
	enum layer layer;
	bool shift, show;
} kb;

static const char *const rows_of[3][3] = {
	{ "qwertyuiop", "asdfghjkl", "zxcvbnm" },
	{ "1234567890", "-/:;()&@_", ".,?!'\"#" },
	{ "[]{}<>^*+=", "$%\\|~`", "" },
};

enum key_kind { K_CHAR, K_BLANK, K_DELETE, K_SHIFT, K_MORE, K_SPACE, K_LAYER };

static struct {
	enum key_kind kind;
	char ch;
} keymap[KEYS];

static void kb_refresh(void)
{
	char masked[200], shown[200];
	size_t n = strlen(kb.password), i;

	if (!n) {
		lv_label_set_text(kb.text, tx(T_PASSWORD));
		lv_obj_set_style_text_color(kb.text, lv_color_hex(0x6E6A63), 0);
	} else {
		if (kb.show) {
			snprintf(masked, sizeof(masked), "%s", kb.password);
		} else {
			masked[0] = '\0';
			for (i = 0; i + 1 < n; i++)
				strcat(masked, "•");
			strncat(masked, kb.password + n - 1, 1);
		}
		tail_copy(shown, sizeof(shown), masked, 26);
		lv_label_set_text(kb.text, shown);
		lv_obj_set_style_text_color(kb.text, lv_color_hex(C_INK), 0);
	}
	if (wifi_password_ok(chosen.sec, kb.password)) {
		lv_obj_set_style_bg_color(kb.join, lv_color_hex(C_AMBER), 0);
		lv_obj_set_style_text_color(kb.join_label, lv_color_hex(C_ON_AMBER), 0);
	} else {
		lv_obj_set_style_bg_color(kb.join, lv_color_hex(C_SELECTED), 0);
		lv_obj_set_style_text_color(kb.join_label, lv_color_hex(0x6E6A63), 0);
	}
}

static void set_key(int i, enum key_kind kind, char ch, const char *label)
{
	char text[2] = { ch, 0 };
	bool fn = kind != K_CHAR;

	keymap[i].kind = kind;
	keymap[i].ch = ch;
	lv_label_set_text(kb.key_labels[i], kind == K_CHAR ? text : label);
	lv_obj_set_style_text_font(kb.key_labels[i], kind == K_MORE || kind == K_LAYER ? fonts.label : fonts.key, 0);
	lv_obj_set_style_text_color(kb.key_labels[i], lv_color_hex(fn ? C_SOFT : C_INK), 0);
	lv_obj_set_style_bg_opa(kb.keys[i], kind == K_BLANK ? LV_OPA_TRANSP : LV_OPA_COVER, 0);
	lv_obj_set_style_bg_color(kb.keys[i], lv_color_hex(fn ? C_CARD : C_SELECTED), 0);
	lv_obj_set_style_border_width(kb.keys[i], fn && kind != K_BLANK ? 1 : 0, 0);
	lv_obj_set_clickable(kb.keys[i], kind != K_BLANK);
}

static void kb_layout(void)
{
	const char *const *rows = rows_of[kb.layer];
	int i = 0, r;
	const char *p;

	for (r = 0; r < 3; r++) {
		if (r == 2) {
			if (kb.layer == LAYER_ABC)
				set_key(i++, K_SHIFT, 0, kb.shift ? "⇪" : "⇧");
			else
				set_key(i++, K_MORE, 0, kb.layer == LAYER_NUM ? "#+=" : "123");
		}
		for (p = rows[r]; *p; p++) {
			char c = *p;

			if (kb.layer == LAYER_ABC && kb.shift && c >= 'a' && c <= 'z')
				c = (char)(c - 'a' + 'A');
			set_key(i++, K_CHAR, c, NULL);
		}
		if (r == 0)
			while (i < 10)
				set_key(i++, K_BLANK, 0, "");
		if (r == 1) {
			while (i < 19)
				set_key(i++, K_BLANK, 0, "");
			set_key(i++, K_DELETE, 0, "⌫");
		}
	}
	while (i < 28)
		set_key(i++, K_BLANK, 0, "");
	set_key(i++, K_SPACE, ' ', "␣");
	set_key(i++, K_LAYER, 0, kb.layer == LAYER_ABC ? "123" : "ABC");
}

static void press_key(lv_event_t *e)
{
	int i = (int)(intptr_t)lv_event_get_user_data(e);
	size_t n = strlen(kb.password);

	switch (keymap[i].kind) {
	case K_CHAR:
	case K_SPACE:
		if (n < 63) {
			kb.password[n] = keymap[i].ch;
			kb.password[n + 1] = '\0';
		}
		if (kb.shift) {
			kb.shift = false;
			kb_layout();
		}
		break;
	case K_DELETE:
		if (n)
			kb.password[n - 1] = '\0';
		break;
	case K_SHIFT:
		kb.shift = !kb.shift;
		kb_layout();
		break;
	case K_MORE:
		kb.layer = kb.layer == LAYER_NUM ? LAYER_SYM : LAYER_NUM;
		kb_layout();
		break;
	case K_LAYER:
		kb.layer = kb.layer == LAYER_ABC ? LAYER_NUM : LAYER_ABC;
		kb.shift = false;
		kb_layout();
		break;
	case K_BLANK:
		break;
	}
	kb_refresh();
}

static void toggle_show(lv_event_t *e)
{
	kb.show = !kb.show;
	kb_refresh();
}

static void join(lv_event_t *e)
{
	if (!wifi_password_ok(chosen.sec, kb.password))
		return;
	if (ui_wifi_ops.connect)
		ui_wifi_ops.connect(chosen.ssid, kb.password);
	memset(kb.password, 0, sizeof(kb.password));
	waiting = true;
	by_phone = false;
	ui_show(SCR_JOINING);
}

static void keyboard_shown(lv_event_t *e)
{
	memset(kb.password, 0, sizeof(kb.password));
	kb.layer = LAYER_ABC;
	kb.shift = false;
	kb.show = false;
	kb_layout();
	kb_refresh();
}

static void build_keyboard(void)
{
	static int32_t cols[] = { LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_FR(1),
				  LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_FR(1),
				  LV_GRID_TEMPLATE_LAST };
	static int32_t rows[] = { LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_TEMPLATE_LAST };
	lv_obj_t *scr = ui_screen(), *bar, *back, *field, *eye, *grid;
	int i;

	lv_obj_set_style_pad_all(scr, 3, 0);
	ui_column(scr, 3);

	bar = ui_box(scr);
	lv_obj_set_size(bar, LV_PCT(100), 40);
	ui_row(bar, 3);
	lv_obj_set_flex_align(bar, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

	back = ui_card(bar);
	lv_obj_set_size(back, 44, 40);
	lv_obj_set_style_radius(back, 6, 0);
	lv_obj_set_style_border_color(back, lv_color_hex(C_LINE), 0);
	ui_pressable(back);
	lv_obj_set_layout(back, LV_LAYOUT_FLEX);
	lv_obj_set_flex_align(back, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	icon_create(back, ICON_BACK, 22, C_INK, 2.2f);
	ui_go_on_click(back, SCR_WIFI);

	field = ui_box(bar);
	lv_obj_set_height(field, 40);
	lv_obj_set_flex_grow(field, 1);
	lv_obj_set_style_bg_color(field, lv_color_hex(0x0C0B0A), 0);
	lv_obj_set_style_bg_opa(field, LV_OPA_COVER, 0);
	lv_obj_set_style_border_color(field, lv_color_hex(C_AMBER), 0);
	lv_obj_set_style_border_width(field, 2, 0);
	lv_obj_set_style_radius(field, 6, 0);
	lv_obj_set_style_pad_left(field, 10, 0);
	lv_obj_set_style_pad_right(field, 4, 0);
	ui_row(field, 8);
	kb.text = ui_label(field, fonts.mono16, C_INK, 0, "");
	lv_obj_set_flex_grow(kb.text, 1);
	lv_label_set_long_mode(kb.text, LV_LABEL_LONG_MODE_CLIP);
	eye = ui_box(field);
	lv_obj_set_size(eye, 36, 32);
	lv_obj_set_layout(eye, LV_LAYOUT_FLEX);
	lv_obj_set_flex_align(eye, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	lv_obj_set_clickable(eye, true);
	icon_create(eye, ICON_EYE, 20, C_MUTED, 2);
	lv_obj_add_event_cb(eye, toggle_show, LV_EVENT_CLICKED, NULL);

	kb.join = ui_box(bar);
	lv_obj_set_size(kb.join, 78, 40);
	lv_obj_set_style_radius(kb.join, 6, 0);
	lv_obj_set_style_bg_opa(kb.join, LV_OPA_COVER, 0);
	lv_obj_set_layout(kb.join, LV_LAYOUT_FLEX);
	lv_obj_set_flex_align(kb.join, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	lv_obj_set_clickable(kb.join, true);
	kb.join_label = ui_label(kb.join, fonts.action, C_ON_AMBER, 0, tx(T_JOIN));
	lv_obj_add_event_cb(kb.join, join, LV_EVENT_CLICKED, NULL);

	grid = ui_box(scr);
	lv_obj_set_width(grid, LV_PCT(100));
	lv_obj_set_flex_grow(grid, 1);
	lv_obj_set_style_pad_row(grid, 3, 0);
	lv_obj_set_style_pad_column(grid, 3, 0);
	lv_obj_set_grid_dsc_array(grid, cols, rows);
	lv_obj_set_layout(grid, LV_LAYOUT_GRID);
	for (i = 0; i < KEYS; i++) {
		lv_obj_t *k = ui_box(grid);

		lv_obj_set_grid_cell(k, LV_GRID_ALIGN_STRETCH, i % 10, 1, LV_GRID_ALIGN_STRETCH, i / 10, 1);
		lv_obj_set_style_radius(k, 6, 0);
		lv_obj_set_style_border_color(k, lv_color_hex(C_LINE), 0);
		lv_obj_set_style_bg_color(k, lv_color_hex(0x3A3631), LV_STATE_PRESSED);
		lv_obj_set_layout(k, LV_LAYOUT_FLEX);
		lv_obj_set_flex_align(k, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
		kb.keys[i] = k;
		kb.key_labels[i] = ui_label(k, fonts.key, C_INK, 0, "");
		lv_obj_add_event_cb(k, press_key, LV_EVENT_CLICKED, (void *)(intptr_t)i);
	}
	lv_obj_add_event_cb(scr, keyboard_shown, LV_EVENT_SCREEN_LOAD_START, NULL);
	keyboard_shown(NULL);
	ui_register(SCR_KEYBOARD, scr);
}

/* ---- Joining, failed, joined ---- */

static struct {
	lv_obj_t *join_title, *join_led, *fail_title, *fail_text, *done_title, *done_web;
} jn;

static lv_timer_t *blink_timer;

static void blink_led(lv_timer_t *t)
{
	static bool dim;

	dim = !dim;
	if (jn.join_led)
		lv_obj_set_style_opa(jn.join_led, dim ? 64 : LV_OPA_COVER, 0);
}

static void try_again(lv_event_t *e)
{
	/* From the page: back to it while the own Wi-Fi is still on. */
	if (by_phone && wv.phone.on) {
		ui_show(SCR_PHONE);
		return;
	}
	ui_show(chosen.sec == SEC_OPEN || chosen.saved ? SCR_WIFI : SCR_KEYBOARD);
}

static void go_home(lv_event_t *e)
{
	ui_show(ui_home());
}

static void build_joining(void)
{
	lv_obj_t *c, *scr = rack_screen(&c), *buttons, *b, *web;

	ui_column(c, 6);
	net_tag_row(c, LED_AMBER, tx(T_JOINING_TAG), &jn.join_led);
	jn.join_title = ui_label(c, fonts.title, C_INK, 0, "");
	lv_obj_set_width(jn.join_title, LV_PCT(100));
	lv_label_set_long_mode(jn.join_title, LV_LABEL_LONG_MODE_DOTS);
	net_paragraph(c, tx(T_JOINING_TEXT));
	ui_register(SCR_JOINING, scr);

	scr = rack_screen(&c);
	ui_column(c, 6);
	net_tag_row(c, LED_RED, tx(T_NOT_JOINED), NULL);
	jn.fail_title = ui_label(c, fonts.title, C_INK, 0, "");
	lv_obj_set_width(jn.fail_title, LV_PCT(100));
	lv_label_set_long_mode(jn.fail_title, LV_LABEL_LONG_MODE_DOTS);
	jn.fail_text = net_paragraph(c, "");
	lv_obj_set_flex_grow(ui_box(c), 1);
	buttons = ui_box(c);
	lv_obj_set_width(buttons, LV_PCT(100));
	ui_row(buttons, 8);
	b = net_button(buttons, true, ICON_COUNT, 0, tx(T_TRY_AGAIN));
	lv_obj_set_height(b, 52);
	lv_obj_set_flex_grow(b, 1);
	lv_obj_add_event_cb(b, try_again, LV_EVENT_CLICKED, NULL);
	b = net_button(buttons, false, ICON_COUNT, 0, tx(T_OTHER_NETWORK));
	lv_obj_set_height(b, 52);
	lv_obj_set_flex_grow(b, 1);
	ui_go_on_click(b, SCR_WIFI);
	ui_register(SCR_JOIN_FAILED, scr);

	scr = rack_screen(&c);
	ui_column(c, 6);
	net_tag_row(c, LED_GREEN, tx(T_ONLINE), NULL);
	jn.done_title = ui_label(c, fonts.title, C_INK, 0, "");
	lv_obj_set_width(jn.done_title, LV_PCT(100));
	lv_label_set_long_mode(jn.done_title, LV_LABEL_LONG_MODE_DOTS);
	net_paragraph(c, tx(T_DONE_TEXT));
	lv_obj_set_flex_grow(ui_box(c), 1);
	web = ui_box(c);
	lv_obj_set_width(web, LV_PCT(100));
	lv_obj_set_style_bg_color(web, lv_color_hex(C_CARD), 0);
	lv_obj_set_style_bg_opa(web, LV_OPA_COVER, 0);
	lv_obj_set_style_border_color(web, lv_color_hex(C_LINE), 0);
	lv_obj_set_style_border_width(web, 1, 0);
	lv_obj_set_style_radius(web, 6, 0);
	lv_obj_set_style_pad_ver(web, 8, 0);
	lv_obj_set_style_pad_hor(web, 12, 0);
	ui_row(web, 10);
	ui_label(web, fonts.label, C_DIM, 2, tx(T_WEB));
	jn.done_web = ui_label(web, fonts.mono20, C_INK, 0, "");
	lv_obj_set_clickable(scr, true);
	lv_obj_add_event_cb(scr, go_home, LV_EVENT_CLICKED, NULL);
	ui_register(SCR_JOINED, scr);

	if (!blink_timer)
		blink_timer = lv_timer_create(blink_led, 550, NULL);
}

/* The API's English errors, in the language set. */
static const char *error_text(const char *error)
{
	if (!strcmp(error, "Wrong password"))
		return tx(T_ERR_WRONG_PASSWORD);
	if (!strcmp(error, "The network did not answer") || !error[0])
		return tx(T_ERR_NO_ANSWER);
	return error;
}

static void update_joining(void)
{
	char buf[96];

	snprintf(buf, sizeof(buf), tx(T_JOINING_TITLE), chosen.ssid);
	lv_label_set_text(jn.join_title, buf);
	snprintf(buf, sizeof(buf), tx(T_FAILED_TITLE), chosen.ssid);
	lv_label_set_text(jn.fail_title, buf);
	lv_label_set_text(jn.fail_text, error_text(wv.job_error));
	snprintf(buf, sizeof(buf), tx(T_CONNECTED_TO), chosen.ssid);
	lv_label_set_text(jn.done_title, buf);
	if (last.address[0])
		snprintf(buf, sizeof(buf), "https://%s", last.address);
	else
		snprintf(buf, sizeof(buf), "…");
	lv_label_set_text(jn.done_web, buf);
}

/* ---- entry points ---- */

void setup_build(void)
{
	build_offline();
	build_wifi();
	build_keyboard();
	build_joining();
	wl.shown_count = -1;
	wl.shown_scanned = false;
}

void setup_update(const struct state *st)
{
	last = *st;
	update_offline();
	update_joining();
}

void ui_wifi_update(const struct wifi_view *v)
{
	bool had_code = wv.setup_code[0] != '\0';

	wv = *v;
	setup_code_update(v);
	webcode_update(v);
	/* A code comes up in front (behind the PIN pad when locked); gone, the screen goes home. */
	if (v->setup_code[0] && !had_code)
		ui_show(SCR_SETUP_CODE);
	else if (!v->setup_code[0] && had_code && ui_current() == SCR_SETUP_CODE)
		ui_show(ui_home());
	network_wifi_update(v);
	phone_update(v);
	/* The page started a join: follow it on the joining screens. */
	if (ui_current() == SCR_PHONE && v->phone.on && v->job == JOB_RUNNING && !waiting) {
		memset(&chosen, 0, sizeof(chosen));
		snprintf(chosen.ssid, sizeof(chosen.ssid), "%s", v->job_ssid);
		chosen.sec = SEC_PSK;
		waiting = true;
		by_phone = true;
		ui_show(SCR_JOINING);
	}
	access_update(v);
	update_refresh(v);
	timezone_update(v);
	update_offline();
	update_wifi();
	update_joining();
	if (waiting && v->job == JOB_DONE) {
		waiting = false;
		ui_show(SCR_JOINED);
	} else if (waiting && v->job == JOB_FAILED) {
		waiting = false;
		ui_show(SCR_JOIN_FAILED);
	}
}

/* For the simulator: pretend a network was picked. */
void setup_choose(const struct wifi_net *n, const char *password)
{
	chosen = *n;
	snprintf(kb.password, sizeof(kb.password), "%s", password);
	kb_refresh();
}
