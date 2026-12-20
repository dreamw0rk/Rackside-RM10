/* The screens, one builder and one update each. Layout follows the design canvas board by board. */
#include <stdio.h>
#include <string.h>

#include "icons.h"
#include "ui.h"

/* ---- Main: a rack unit with the clock, the network, the processor and the video ---- */

static struct {
	lv_obj_t *brand, *web_chip, *ml_chip, *date, *time;
	lv_obj_t *net_key, *net_value, *bars, *bar[4], *cable, *net_led, *temp, *up;
	lv_obj_t *strip_on, *ip, *hdmi_led, *hdmi, *watch, *watching;
	lv_obj_t *strip_off, *hdmi_led_off, *hdmi_off;
} m;

static lv_obj_t *led_item(lv_obj_t *parent, lv_obj_t **led, lv_obj_t **label, enum led state, const char *text)
{
	lv_obj_t *item = ui_box(parent), *l;

	ui_row(item, 7);
	l = ui_led(item, state);
	if (led)
		*led = l;
	*label = ui_label(item, fonts.mono13, C_SOFT, 0, text);
	return item;
}

/* The status strip at the bottom of the unit: 34 px, a line on top. */
static lv_obj_t *strip(lv_obj_t *parent)
{
	lv_obj_t *s = ui_box(parent);

	lv_obj_set_size(s, LV_PCT(100), 34);
	lv_obj_set_style_bg_color(s, lv_color_hex(C_STRIP), 0);
	lv_obj_set_style_bg_opa(s, LV_OPA_COVER, 0);
	lv_obj_set_style_border_color(s, lv_color_hex(C_LINE), 0);
	lv_obj_set_style_border_width(s, 1, 0);
	lv_obj_set_style_border_side(s, LV_BORDER_SIDE_TOP, 0);
	lv_obj_set_style_pad_hor(s, 14, 0);
	ui_row(s, 14);
	return s;
}

static lv_obj_t *key(lv_obj_t *grid, int row, const char *text)
{
	lv_obj_t *k = ui_label(grid, fonts.label, C_DIM, 2, text);

	lv_obj_set_grid_cell(k, LV_GRID_ALIGN_START, 0, 1, LV_GRID_ALIGN_CENTER, row, 1);
	return k;
}

static lv_obj_t *value(lv_obj_t *grid, int row, int span)
{
	lv_obj_t *v = ui_label(grid, fonts.mono14, C_INK, 0, "");

	lv_obj_set_grid_cell(v, LV_GRID_ALIGN_STRETCH, 1, span, LV_GRID_ALIGN_CENTER, row, 1);
	lv_label_set_long_mode(v, LV_LABEL_LONG_MODE_DOTS);
	return v;
}

/* A tap on the home opens the menu, or the setup when there is no network. */
static void tap_home(lv_event_t *e)
{
	ui_show(ui_home() == SCR_MAIN ? SCR_PANEL : SCR_OFFLINE);
}

static void open_web_chip(lv_event_t *e)
{
	webcode_open();
}

void main_web_chip(bool on)
{
	if (m.web_chip)
		lv_obj_set_hidden(m.web_chip, !on);
}

static void open_ml_chip(lv_event_t *e)
{
	mlpair_open();
}

void main_ml_chip(bool on)
{
	if (m.ml_chip)
		lv_obj_set_hidden(m.ml_chip, !on);
}

static void build_main(void)
{
	static int32_t cols[] = { LV_GRID_CONTENT, LV_GRID_FR(1), LV_GRID_CONTENT, LV_GRID_TEMPLATE_LAST };
	static int32_t rows[] = { LV_GRID_CONTENT, LV_GRID_CONTENT, LV_GRID_CONTENT, LV_GRID_TEMPLATE_LAST };
	static const int bar_h[4] = { 5, 8, 11, 14 };
	lv_obj_t *scr = ui_screen(), *unit, *top, *head, *mid, *card, *mark, *s;
	int i;

	ui_row(scr, 0);
	lv_obj_set_flex_align(scr, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
	ui_ear(scr, LV_BORDER_SIDE_RIGHT);
	unit = ui_box(scr);
	lv_obj_set_height(unit, SCREEN_H);
	lv_obj_set_flex_grow(unit, 1);
	ui_column(unit, 0);
	ui_ear(scr, LV_BORDER_SIDE_LEFT);

	top = ui_box(unit);
	lv_obj_set_width(top, LV_PCT(100));
	lv_obj_set_flex_grow(top, 1);
	lv_obj_set_style_pad_top(top, 10, 0);
	lv_obj_set_style_pad_hor(top, 14, 0);
	ui_column(top, 0);

	head = ui_box(top);
	lv_obj_set_width(head, LV_PCT(100));
	ui_row(head, 8);
	m.brand = ui_tape(head, fonts.label, "");
	lv_obj_set_style_bg_color(m.brand, lv_color_hex(C_AMBER), 0);
	lv_obj_set_style_text_color(m.brand, lv_color_hex(C_ON_AMBER), 0);
	/* A request for root that is live and not in front: the WebCode frame's amber tag, a tap away from its code. */
	/* Outlined, like the HDR badge: a filled amber tag beside the brand would read as one strip. */
	m.web_chip = ui_label(head, fonts.label, C_AMBER, 2, tx(T_WEB_CHIP));
	lv_obj_set_style_border_color(m.web_chip, lv_color_hex(C_AMBER), 0);
	lv_obj_set_style_border_width(m.web_chip, 1, 0);
	lv_obj_set_style_radius(m.web_chip, 6, 0);
	lv_obj_set_style_pad_ver(m.web_chip, 1, 0);
	lv_obj_set_style_pad_hor(m.web_chip, 8, 0);
	lv_obj_set_ext_click_area(m.web_chip, 8);
	lv_obj_set_clickable(m.web_chip, true);
	lv_obj_add_event_cb(m.web_chip, open_web_chip, LV_EVENT_CLICKED, NULL);
	lv_obj_set_hidden(m.web_chip, true);
	m.ml_chip = ui_label(head, fonts.label, C_AMBER, 2, tx(T_ML_PAIR_CHIP));
	lv_obj_set_style_border_color(m.ml_chip, lv_color_hex(C_AMBER), 0);
	lv_obj_set_style_border_width(m.ml_chip, 1, 0);
	lv_obj_set_style_radius(m.ml_chip, 6, 0);
	lv_obj_set_style_pad_ver(m.ml_chip, 1, 0);
	lv_obj_set_style_pad_hor(m.ml_chip, 8, 0);
	lv_obj_set_ext_click_area(m.ml_chip, 8);
	lv_obj_set_clickable(m.ml_chip, true);
	lv_obj_add_event_cb(m.ml_chip, open_ml_chip, LV_EVENT_CLICKED, NULL);
	lv_obj_set_hidden(m.ml_chip, true);
	lv_obj_set_flex_grow(ui_box(head), 1);
	m.date = ui_label(head, fonts.mono13, C_MUTED, 1, "");

	mid = ui_box(top);
	lv_obj_set_width(mid, LV_PCT(100));
	lv_obj_set_flex_grow(mid, 1);
	ui_row(mid, 14);
	m.time = ui_label(mid, fonts.clock, C_INK, -2, "");

	card = ui_box(mid);
	lv_obj_set_height(card, LV_SIZE_CONTENT);
	lv_obj_set_flex_grow(card, 1);
	lv_obj_set_style_bg_color(card, lv_color_hex(C_CARD), 0);
	lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
	lv_obj_set_style_border_color(card, lv_color_hex(C_LINE), 0);
	lv_obj_set_style_border_width(card, 1, 0);
	lv_obj_set_style_radius(card, 6, 0);
	lv_obj_set_style_pad_ver(card, 8, 0);
	lv_obj_set_style_pad_hor(card, 10, 0);
	lv_obj_set_style_pad_row(card, 5, 0);
	lv_obj_set_style_pad_column(card, 10, 0);
	lv_obj_set_grid_dsc_array(card, cols, rows);
	lv_obj_set_layout(card, LV_LAYOUT_GRID);

	m.net_key = key(card, 0, "");
	m.net_value = value(card, 0, 1);
	mark = ui_box(card);
	lv_obj_set_grid_cell(mark, LV_GRID_ALIGN_END, 2, 1, LV_GRID_ALIGN_CENTER, 0, 1);
	m.bars = ui_box(mark);
	lv_obj_set_height(m.bars, 14);
	ui_row(m.bars, 2);
	lv_obj_set_flex_align(m.bars, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
	for (i = 0; i < 4; i++) {
		m.bar[i] = ui_box(m.bars);
		lv_obj_set_size(m.bar[i], 4, bar_h[i]);
		lv_obj_set_style_radius(m.bar[i], 1, 0);
		lv_obj_set_style_bg_opa(m.bar[i], LV_OPA_COVER, 0);
	}
	m.cable = icon_create(mark, ICON_CABLE, 16, C_AMBER, 2);
	m.net_led = ui_led(mark, LED_RED);

	key(card, 1, tx(T_TEMP));
	m.temp = value(card, 1, 2);
	key(card, 2, tx(T_UP));
	m.up = value(card, 2, 2);

	/* Online strip: address, HDMI, viewers. */
	m.strip_on = s = strip(unit);
	led_item(s, NULL, &m.ip, LED_GREEN, "");
	led_item(s, &m.hdmi_led, &m.hdmi, LED_GREEN, "");
	lv_obj_set_flex_grow(ui_box(s), 1);
	m.watch = ui_box(s);
	ui_row(m.watch, 7);
	icon_create(m.watch, ICON_EYE, 18, C_AMBER, 2.2f);
	m.watching = ui_label(m.watch, fonts.mono13, C_SOFT, 0, "");

	/* Offline strip: no address, HDMI, the way to set up the network. */
	m.strip_off = s = strip(unit);
	led_item(s, NULL, &(lv_obj_t *){ NULL }, LED_RED, tx(T_NO_ADDRESS));
	led_item(s, &m.hdmi_led_off, &m.hdmi_off, LED_GREEN, "");
	lv_obj_set_flex_grow(ui_box(s), 1);
	ui_label(s, fonts.label, C_AMBER, 0, tx(T_TAP_SETUP));

	lv_obj_set_clickable(scr, true);
	lv_obj_add_event_cb(scr, tap_home, LV_EVENT_CLICKED, NULL);
	ui_register(SCR_MAIN, scr);
}

/* First word of the system's name, in capitals: the brand on the amber tape. */
static void brand_of(char *buf, size_t len, const char *os_name)
{
	upper_copy(buf, len, os_name);
	buf[strcspn(buf, " ")] = '\0';
}

static void update_main(const struct state *st)
{
	char buf[64];
	struct tm tm;
	int bars = signal_bars(st->signal_dbm), i;
	bool online = st->net != NET_NONE && st->address[0];

	brand_of(buf, sizeof(buf), st->os_name);
	lv_label_set_text(m.brand, buf);
	if (clock_is_set(st->now)) {
		localtime_r(&st->now, &tm);
		format_date(buf, sizeof(buf), &tm, i18n_get());
		lv_label_set_text(m.date, buf);
		format_time(buf, sizeof(buf), &tm);
		lv_label_set_text(m.time, buf);
	} else {
		lv_label_set_text(m.date, tx(T_CLOCK_NOT_SET));
		lv_label_set_text(m.time, "--:--");
	}

	lv_obj_set_hidden(m.bars, !online || st->net != NET_WIFI);
	lv_obj_set_hidden(m.cable, !online || st->net != NET_CABLE);
	lv_obj_set_hidden(m.net_led, online);
	lv_obj_set_style_text_color(m.net_value, lv_color_hex(online ? C_INK : C_RED), 0);
	if (!online) {
		lv_label_set_text(m.net_key, tx(T_NET));
		lv_label_set_text(m.net_value, tx(T_NONE));
	} else if (st->net == NET_WIFI) {
		lv_label_set_text(m.net_key, "WI-FI");
		lv_label_set_text(m.net_value, st->ssid);
		for (i = 0; i < 4; i++)
			lv_obj_set_style_bg_color(m.bar[i], lv_color_hex(i < bars ? C_AMBER : C_OFF), 0);
	} else {
		lv_label_set_text(m.net_key, tx(T_LAN));
		format_link(buf, sizeof(buf), st->link_mbps);
		lv_label_set_text(m.net_value, buf);
	}
	if (st->temp_known)
		snprintf(buf, sizeof(buf), "%d °C", st->temp_c);
	else
		snprintf(buf, sizeof(buf), "–");
	lv_label_set_text(m.temp, buf);
	format_uptime_short(buf, sizeof(buf), st->uptime_s);
	lv_label_set_text(m.up, buf);

	lv_obj_set_hidden(m.strip_on, !online);
	lv_obj_set_hidden(m.strip_off, online);
	format_hdmi(buf, sizeof(buf), st, i18n_get());
	lv_label_set_text(m.hdmi, buf);
	lv_label_set_text(m.hdmi_off, buf);
	ui_led_set(m.hdmi_led, st->hdmi_signal ? LED_GREEN : LED_OFF);
	ui_led_set(m.hdmi_led_off, st->hdmi_signal ? LED_GREEN : LED_OFF);
	lv_label_set_text(m.ip, st->address);
	if (st->watching > 0) {
		snprintf(buf, sizeof(buf), "%d", st->watching);
		lv_label_set_text(m.watching, buf);
	}
	lv_obj_set_hidden(m.watch, st->watching <= 0);
}

/* ---- Panel: the menu ---- */

static struct {
	lv_obj_t *network, *wifi, *hdmi, *access, *device;
} pn;

static lv_obj_t *tile(lv_obj_t *grid, int col, int row, enum icon icon, const char *text, enum screen_id to,
		      bool with_led)
{
	lv_obj_t *t = ui_card(grid), *led = NULL;

	lv_obj_set_grid_cell(t, LV_GRID_ALIGN_STRETCH, col, 1, LV_GRID_ALIGN_STRETCH, row, 1);
	ui_column(t, 8);
	lv_obj_set_flex_align(t, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	ui_pressable(t);
	if (with_led) {
		led = ui_led(t, LED_OFF);
		lv_obj_set_ignore_layout(led, true);
		/* top: 9px; right: 9px, from the outer edge (the card has a 1 px border) */
		lv_obj_align(led, LV_ALIGN_TOP_RIGHT, -8, 8);
	}
	icon_create(t, icon, 26, C_INK, 2);
	ui_label(t, fonts.body16, C_INK, 0, text);
	if (to != SCR_COUNT)
		ui_go_on_click(t, to);
	else
		lv_obj_set_clickable(t, true);
	return led;
}

static void build_panel(void)
{
	static int32_t cols[] = { LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_TEMPLATE_LAST };
	static int32_t rows[] = { LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_TEMPLATE_LAST };
	lv_obj_t *scr = ui_screen();

	lv_obj_set_style_pad_all(scr, 6, 0);
	lv_obj_set_style_pad_row(scr, 6, 0);
	lv_obj_set_style_pad_column(scr, 6, 0);
	lv_obj_set_grid_dsc_array(scr, cols, rows);
	lv_obj_set_layout(scr, LV_LAYOUT_GRID);

	tile(scr, 0, 0, ICON_CLOCK, tx(T_CLOCK), SCR_MAIN, false);
	pn.network = tile(scr, 1, 0, ICON_NETWORK, tx(T_NETWORK), SCR_NETWORK, true);
	pn.wifi = tile(scr, 2, 0, ICON_WIFI, tx(T_WIFI), SCR_WIFI, true);
	pn.hdmi = tile(scr, 3, 0, ICON_HDMI, tx(T_HDMI_INPUT), SCR_HDMI, true);
	pn.access = tile(scr, 0, 1, ICON_SERIAL, tx(T_ACCESS), SCR_ACCESS, true);
	tile(scr, 1, 1, ICON_DISPLAY, tx(T_DISPLAY), SCR_DISPLAY, false);
	pn.device = tile(scr, 2, 1, ICON_DEVICE, tx(T_DEVICE), SCR_DEVICE, true);
	tile(scr, 3, 1, ICON_LOCK, tx(T_LOCK), SCR_LOCK, false);
	ui_register(SCR_PANEL, scr);
}

static void update_panel(const struct state *st)
{
	ui_led_set(pn.network, st->address[0] ? LED_GREEN : LED_OFF);
	ui_led_set(pn.wifi, st->net == NET_WIFI && st->address[0] ? LED_GREEN : LED_OFF);
	ui_led_set(pn.hdmi, st->hdmi_signal ? LED_GREEN : LED_OFF);
}

/* Green while SSH or the serial console is on. */
void panel_access_led(bool on)
{
	ui_led_set(pn.access, on ? LED_GREEN : LED_OFF);
}

/* Amber while a newer release is known; no light otherwise (the canvas board Menu, lever update). */
void panel_update_led(bool on)
{
	if (pn.device) {
		ui_led_set(pn.device, on ? LED_AMBER : LED_OFF);
		lv_obj_set_hidden(pn.device, !on);
	}
}

/* ---- Device ---- */

static struct {
	lv_obj_t *model, *system, *build, *serial, *uptime, *web, *mark;
} dv;

/* One line per value, always: the left column fills what the right one leaves and cuts with dots; the right
 * column (short values: build, uptime) is as wide as its content. A label in dots mode only cuts when its
 * height is fixed; with a content height it wraps, which pushed the web row off the screen. */
static lv_obj_t *field(lv_obj_t *grid, int col, int row, const char *name, const lv_font_t *font)
{
	lv_obj_t *cell = ui_box(grid), *value;

	lv_obj_set_grid_cell(cell, col == 0 ? LV_GRID_ALIGN_STRETCH : LV_GRID_ALIGN_START, col, 1,
			     LV_GRID_ALIGN_START, row, 1);
	ui_column(cell, 0);
	ui_label(cell, fonts.label, C_MUTED, 2, name);
	value = ui_label(cell, font, C_INK, 0, "");
	lv_obj_set_height(value, lv_font_get_line_height(font));
	if (col == 0) {
		lv_obj_set_width(value, LV_PCT(100));
		lv_label_set_long_mode(value, LV_LABEL_LONG_MODE_DOTS);
	}
	return value;
}

/* The System cell opens Software update: the whole cell is the target, with a › after the version and,
 * while a newer release is known, an amber UPDATE after the label (the canvas board Device). */
static void system_cell(lv_obj_t *value)
{
	lv_obj_t *cell = lv_obj_get_parent(value), *label = lv_obj_get_child(cell, 0), *head, *line, *chevron;

	head = ui_box(cell);
	ui_row(head, 6);
	lv_obj_move_to_index(head, 0);
	lv_obj_set_parent(label, head);
	dv.mark = ui_box(head);
	ui_row(dv.mark, 6);
	ui_led(dv.mark, LED_AMBER);
	ui_label(dv.mark, fonts.label, C_AMBER, 2, tx(T_UPDATE_MARK));
	lv_obj_set_hidden(dv.mark, true);

	line = ui_box(cell);
	lv_obj_set_width(line, LV_PCT(100));
	ui_row(line, 6);
	lv_obj_set_parent(value, line);
	lv_obj_set_width(value, LV_SIZE_CONTENT);
	lv_obj_set_flex_grow(value, 0);
	lv_obj_set_style_max_width(value, LV_PCT(90), 0);
	chevron = ui_label(line, fonts.body17, C_MUTED, 0, "›");
	(void)chevron;
	ui_pressable(cell);
	ui_go_on_click(cell, SCR_UPDATE);
}

void device_update_mark(bool on)
{
	if (dv.mark)
		lv_obj_set_hidden(dv.mark, !on);
}

static void build_device(void)
{
	static int32_t cols[] = { LV_GRID_FR(1), LV_GRID_CONTENT, LV_GRID_TEMPLATE_LAST };
	static int32_t rows[] = { LV_GRID_CONTENT, LV_GRID_CONTENT, LV_GRID_TEMPLATE_LAST };
	lv_obj_t *scr, *content, *head, *tags, *chip, *dl, *web;

	content = ui_back_screen(&scr, SCR_PANEL);
	lv_obj_set_style_pad_ver(content, 8, 0);
	ui_column(content, 6);

	head = ui_box(content);
	lv_obj_set_width(head, LV_PCT(100));
	ui_row(head, 10);
	lv_obj_set_flex_align(head, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	ui_label(head, fonts.title, C_INK, 0, tx(T_DEVICE));
	tags = ui_box(head);
	ui_row(tags, 8);
	dv.model = ui_tape(tags, fonts.small, "");
	lv_obj_set_style_pad_hor(dv.model, 6, 0);
	chip = ui_card(tags);
	lv_obj_set_height(chip, 30);
	lv_obj_set_style_radius(chip, 8, 0);
	lv_obj_set_style_border_color(chip, lv_color_hex(C_LINE), 0);
	lv_obj_set_style_pad_hor(chip, 10, 0);
	lv_obj_set_layout(chip, LV_LAYOUT_FLEX);
	lv_obj_set_flex_align(chip, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	ui_pressable(chip);
	ui_label(chip, fonts.label, C_INK, 1, tx(T_CREDITS_TAG));
	ui_go_on_click(chip, SCR_CREDITS);

	dl = ui_card(content);
	lv_obj_set_width(dl, LV_PCT(100));
	lv_obj_set_style_pad_ver(dl, 5, 0);
	lv_obj_set_style_pad_hor(dl, 12, 0);
	lv_obj_set_style_pad_row(dl, 2, 0);
	lv_obj_set_style_pad_column(dl, 14, 0);
	lv_obj_set_grid_dsc_array(dl, cols, rows);
	lv_obj_set_layout(dl, LV_LAYOUT_GRID);
	dv.system = field(dl, 0, 0, tx(T_SYSTEM), fonts.body17);
	system_cell(dv.system);
	dv.build = field(dl, 1, 0, tx(T_BUILD), fonts.mono16);
	dv.serial = field(dl, 0, 1, tx(T_SERIAL_NUMBER), fonts.mono16);
	dv.uptime = field(dl, 1, 1, tx(T_UP_FOR), fonts.body17);

	/* The web address in a card, as on the Wi-Fi joined screen. */
	web = ui_box(content);
	lv_obj_set_width(web, LV_PCT(100));
	lv_obj_set_style_bg_color(web, lv_color_hex(C_CARD), 0);
	lv_obj_set_style_bg_opa(web, LV_OPA_COVER, 0);
	lv_obj_set_style_border_color(web, lv_color_hex(C_LINE), 0);
	lv_obj_set_style_border_width(web, 1, 0);
	lv_obj_set_style_radius(web, 6, 0);
	lv_obj_set_style_pad_ver(web, 6, 0);
	lv_obj_set_style_pad_hor(web, 12, 0);
	ui_row(web, 10);
	ui_label(web, fonts.label, C_DIM, 2, tx(T_WEB));
	dv.web = ui_label(web, fonts.mono20, C_INK, 0, "");
	lv_obj_set_flex_grow(dv.web, 1);
	lv_label_set_long_mode(dv.web, LV_LABEL_LONG_MODE_DOTS);
	/* The row is a link to Web access (the canvas board Device): a › at its end, the whole row the target. */
	ui_label(web, fonts.body18, C_MUTED, 0, "›");
	ui_pressable(web);
	ui_go_on_click(web, SCR_WEB_ACCESS);

	ui_register(SCR_DEVICE, scr);
}

static void update_device(const struct state *st)
{
	char buf[96];

	upper_copy(buf, sizeof(buf), st->model);
	lv_label_set_text(dv.model, buf);
	snprintf(buf, sizeof(buf), "%s%s%s", st->os_name, st->os_version[0] ? " " : "", st->os_version);
	lv_label_set_text(dv.system, buf);
	lv_label_set_text(dv.build, st->build);
	lv_label_set_text(dv.serial, st->serial);
	format_uptime(buf, sizeof(buf), st->uptime_s, i18n_get());
	lv_label_set_text(dv.uptime, buf);
	if (st->address[0])
		snprintf(buf, sizeof(buf), "https://%s", st->address);
	else
		snprintf(buf, sizeof(buf), "%s", tx(T_NO_NETWORK_LOWER));
	lv_label_set_text(dv.web, buf);
}

/* ---- Booting ---- */

#define STEPS 4
static struct {
	lv_obj_t *name, *leds[STEPS], *labels[STEPS], *message, *version, *rack_amber;
} bt;
static lv_obj_t *blinking[STEPS + 1];
static lv_timer_t *blinker;

static void blink(lv_timer_t *t)
{
	static bool dim;
	size_t i;

	dim = !dim;
	for (i = 0; i < sizeof(blinking) / sizeof(blinking[0]); i++)
		if (blinking[i])
			lv_obj_set_style_opa(blinking[i], dim ? 64 : LV_OPA_COVER, 0);
}

static void draw_vents(lv_event_t *e)
{
	lv_obj_t *obj = lv_event_get_target_obj(e);
	lv_layer_t *layer = lv_event_get_layer(e);
	lv_draw_rect_dsc_t d;
	lv_area_t box, bar;

	lv_obj_get_coords(obj, &box);
	lv_draw_rect_dsc_init(&d);
	d.bg_color = lv_color_hex(C_EDGE);
	for (bar.x1 = box.x1; bar.x1 <= box.x2; bar.x1 += 6) {
		bar.x2 = LV_MIN(bar.x1 + 2, box.x2);
		bar.y1 = box.y1;
		bar.y2 = box.y2;
		lv_draw_rect(layer, &d, &bar);
	}
}

static const enum text step_names[STEPS] = { T_STEP_SYSTEM, T_STEP_NETWORK, T_STEP_VIDEO, T_STEP_WEB };
static const enum text step_messages[STEPS] = { T_MSG_SYSTEM, T_MSG_NETWORK, T_MSG_VIDEO, T_MSG_WEB };

static void build_booting(void)
{
	static int32_t cols[] = { LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_TEMPLATE_LAST };
	static int32_t rows[] = { LV_GRID_CONTENT, LV_GRID_TEMPLATE_LAST };
	lv_obj_t *scr = ui_screen(), *rack, *vents, *steps, *foot;
	int i;

	lv_obj_set_style_pad_hor(scr, 22, 0);
	ui_column(scr, 16);
	lv_obj_set_flex_align(scr, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);

	rack = ui_box(scr);
	lv_obj_set_size(rack, LV_PCT(100), 50);
	lv_obj_set_style_bg_color(rack, lv_color_hex(C_RACK), 0);
	lv_obj_set_style_bg_opa(rack, LV_OPA_COVER, 0);
	lv_obj_set_style_border_color(rack, lv_color_hex(C_RACK_EDGE), 0);
	lv_obj_set_style_border_width(rack, 1, 0);
	lv_obj_set_style_radius(rack, 4, 0);
	lv_obj_set_style_pad_hor(rack, 12, 0);
	ui_row(rack, 12);
	ui_screw(rack, 8);
	bt.name = ui_tape(rack, fonts.label, "");
	lv_obj_set_style_pad_hor(bt.name, 8, 0);
	lv_obj_set_style_pad_ver(bt.name, 3, 0);
	vents = ui_box(rack);
	lv_obj_set_height(vents, 16);
	lv_obj_set_flex_grow(vents, 1);
	lv_obj_add_event_cb(vents, draw_vents, LV_EVENT_DRAW_MAIN, NULL);
	ui_led(rack, LED_GREEN);
	bt.rack_amber = ui_led(rack, LED_AMBER);
	blinking[STEPS] = bt.rack_amber;
	ui_screw(rack, 8);

	steps = ui_box(scr);
	lv_obj_set_width(steps, LV_PCT(100));
	lv_obj_set_style_pad_column(steps, 8, 0);
	lv_obj_set_grid_dsc_array(steps, cols, rows);
	lv_obj_set_layout(steps, LV_LAYOUT_GRID);
	for (i = 0; i < STEPS; i++) {
		lv_obj_t *item = ui_box(steps);

		lv_obj_set_grid_cell(item, LV_GRID_ALIGN_START, i, 1, LV_GRID_ALIGN_CENTER, 0, 1);
		ui_row(item, 7);
		bt.leds[i] = ui_led(item, LED_OFF);
		bt.labels[i] = ui_label(item, fonts.label, C_DIM, 1, tx(step_names[i]));
	}

	foot = ui_box(scr);
	lv_obj_set_width(foot, LV_PCT(100));
	ui_row(foot, 10);
	lv_obj_set_flex_align(foot, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	bt.message = ui_label(foot, fonts.body15, C_MUTED, 0, "");
	bt.version = ui_label(foot, fonts.mono13, C_MUTED, 0, "");

	/* Built again at each language change: one timer only, or an even count of them cancels the blink. */
	if (!blinker)
		blinker = lv_timer_create(blink, 550, NULL);
	ui_register(SCR_BOOTING, scr);
}

/* Booting steps, done in order: system (this app runs), network, video, web. */
static int boot_step(const struct state *st)
{
	if (!st->address[0])
		return 1;
	if (!st->video_ready)
		return 2;
	if (!st->web_ready)
		return 3;
	return STEPS;
}

static void update_booting(const struct state *st)
{
	char buf[96];
	int step = boot_step(st), i;

	upper_copy(buf, sizeof(buf), st->os_name);
	lv_label_set_text(bt.name, buf);
	for (i = 0; i < STEPS; i++) {
		lv_obj_set_style_opa(bt.leds[i], LV_OPA_COVER, 0);
		blinking[i] = NULL;
		if (i < step) {
			ui_led_set(bt.leds[i], LED_GREEN);
			lv_obj_set_style_text_color(bt.labels[i], lv_color_hex(C_SOFT), 0);
		} else if (i == step) {
			ui_led_set(bt.leds[i], LED_AMBER);
			lv_obj_set_style_text_color(bt.labels[i], lv_color_hex(C_INK), 0);
			blinking[i] = bt.leds[i];
		} else {
			ui_led_set(bt.leds[i], LED_OFF);
			lv_obj_set_style_text_color(bt.labels[i], lv_color_hex(C_DIM), 0);
		}
	}
	lv_label_set_text(bt.message, tx(step < STEPS ? step_messages[step] : T_READY));
	if (st->os_version[0])
		snprintf(buf, sizeof(buf), "%s · %s", st->os_version, st->build);
	else
		snprintf(buf, sizeof(buf), "%s", st->build);
	lv_label_set_text(bt.version, buf);
}

/* ---- Hardware error ---- */

static struct {
	lv_obj_t *part, *title, *text, *button, *fill, *label;
	bool done;
} er;

static void fill_width(void *obj, int32_t v)
{
	lv_obj_set_width(obj, v);
}

static void hold_done(lv_anim_t *a)
{
	er.done = true;
	lv_label_set_text(er.label, tx(T_RESTARTING));
	if (ui_restart_cb)
		ui_restart_cb();
}

static void hold(lv_event_t *e)
{
	lv_event_code_t code = lv_event_get_code(e);

	if (er.done)
		return;
	if (code == LV_EVENT_PRESSED) {
		lv_anim_t a;

		lv_anim_init(&a);
		lv_anim_set_var(&a, er.fill);
		lv_anim_set_exec_cb(&a, fill_width);
		lv_anim_set_values(&a, 0, lv_obj_get_width(er.button));
		lv_anim_set_duration(&a, 1000);
		lv_anim_set_completed_cb(&a, hold_done);
		lv_anim_start(&a);
	} else {
		lv_anim_delete(er.fill, fill_width);
		lv_obj_set_width(er.fill, 0);
	}
}

static void build_error(void)
{
	lv_obj_t *scr = ui_screen(), *part, *bottom;

	lv_obj_set_style_pad_ver(scr, 12, 0);
	lv_obj_set_style_pad_hor(scr, 16, 0);
	ui_column(scr, 6);

	part = ui_box(scr);
	ui_row(part, 8);
	ui_led(part, LED_RED);
	er.part = ui_label(part, fonts.label, C_RED, 2, "");
	er.title = ui_label(scr, fonts.title, C_INK, 0, "");
	er.text = ui_label(scr, fonts.body15, C_SOFT, 0, "");
	lv_obj_set_width(er.text, LV_PCT(100));
	lv_label_set_long_mode(er.text, LV_LABEL_LONG_MODE_WRAP);

	/* margin-top: auto */
	lv_obj_set_flex_grow(ui_box(scr), 1);
	bottom = ui_box(scr);
	lv_obj_set_width(bottom, LV_PCT(100));
	ui_row(bottom, 12);

	er.button = ui_box(bottom);
	lv_obj_set_height(er.button, 48);
	lv_obj_set_style_pad_hor(er.button, 22, 0);
	lv_obj_set_style_radius(er.button, 12, 0);
	lv_obj_set_style_clip_corner(er.button, true, 0);
	lv_obj_set_style_bg_color(er.button, lv_color_hex(C_AMBER), 0);
	lv_obj_set_style_bg_opa(er.button, LV_OPA_COVER, 0);
	lv_obj_set_clickable(er.button, true);
	ui_row(er.button, 0);
	er.fill = ui_box(er.button);
	lv_obj_set_ignore_layout(er.fill, true);
	lv_obj_set_size(er.fill, 0, 48);
	lv_obj_set_pos(er.fill, -22, 0);
	lv_obj_set_style_bg_color(er.fill, lv_color_hex(C_ON_AMBER), 0);
	lv_obj_set_style_bg_opa(er.fill, 56, 0);
	er.label = ui_label(er.button, fonts.button, C_ON_AMBER, 0, tx(T_HOLD_RESTART));
	lv_obj_add_event_cb(er.button, hold, LV_EVENT_PRESSED, NULL);
	lv_obj_add_event_cb(er.button, hold, LV_EVENT_RELEASED, NULL);
	lv_obj_add_event_cb(er.button, hold, LV_EVENT_PRESS_LOST, NULL);
	{
		lv_obj_t *hint = ui_label(bottom, fonts.body14, C_MUTED, 0, tx(T_HOLD_HINT));

		/* Portuguese runs longer: the hint wraps beside the button. */
		lv_obj_set_flex_grow(hint, 1);
		lv_label_set_long_mode(hint, LV_LABEL_LONG_MODE_WRAP);
	}

	ui_set_error("HARDWARE · LT6911C", tx(T_ERR_CAPTURE_TITLE), tx(T_ERR_CAPTURE_TEXT));
	ui_register(SCR_ERROR, scr);
}

void ui_set_error(const char *part, const char *title, const char *text)
{
	lv_label_set_text(er.part, part);
	lv_label_set_text(er.title, title);
	lv_label_set_text(er.text, text);
}

/* ---- All screens ---- */

void ui_init(enum screen_id first)
{
	build_booting();
	build_main();
	build_panel();
	build_device();
	credits_build(ui_credits_path);
	display_build();
	network_build();
	lock_build();
	access_build();
	timezone_build();
	setup_code_build();
	webcode_build();
	reset_build();
	phone_build();
	update_build();
	web_access_build();
	btnrec_build();
	forgot_build();
	mlpair_build();
	build_error();
	setup_build();
	hdmi_build();
	ui_show(first);
}

void ui_rebuild(void)
{
	enum screen_id shown = ui_current();

	ui_forget_screens();
	memset(blinking, 0, sizeof(blinking));
	er.done = false;
	ui_init(shown == SCR_COUNT ? SCR_MAIN : shown);
}

void ui_update(const struct state *st)
{
	update_booting(st);
	update_main(st);
	update_panel(st);
	update_device(st);
	credits_update(st);
	network_update(st);
	setup_update(st);
	hdmi_update(st);
	setup_code_address(st->address);
	web_access_address(st->address);
	btnrec_address(st->address);
	mlpair_update(st);
}
