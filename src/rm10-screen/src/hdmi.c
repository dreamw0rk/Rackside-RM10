/*
 * HDMI input and its live preview. Layout follows the design canvas boards Hdmi and HdmiPreview; the
 * live state copies the app's session rail (steady green LED, LIVE in amber mono 11).
 */
#include <stdio.h>
#include <string.h>

/* The image cache is not in lvgl.h: the frame changes in place, so its cached copy goes. */
#include "src/misc/cache/instance/lv_image_cache.h"

#include "icons.h"
#include "preview.h"
#include "ui.h"

struct ui_preview_ops ui_preview_ops;

static struct {
	lv_obj_t *signal_led, *signal, *ml_badge, *res, *hz, *watch_led, *watching, *out, *preview, *preview_label;
	lv_obj_t *res_row, *hdr, *nosig, *nosig_head, *nosig_line, *icon_preview, *icon_wake;
	bool can_preview, have;
	uint32_t sent_at;           /* when Wake was pressed, 0 when not lately */
	uint32_t off_since;         /* when the signal went, 0 while there is one */
	bool was_on;
	struct hdr_badge badge;     /* HDR: the computer sends bt2020; kept through a relock */
	struct state last;
} hd;

#define SENT_MS 3000
#define NO_SIGNAL_MS 1500           /* the input drops for a moment when the resolution changes */
#define LUMA_EVERY_MS 1000

static struct {
	lv_obj_t *img, *led, *rate, *w, *h, *hz;
	lv_obj_t *off, *off_line, *off_button, *off_label, *off_icon;  /* the screen is off */
	lv_obj_t *wait;  /* before the first frame */
	struct blank blank;
	uint32_t luma_at, sent_at;
	lv_image_dsc_t dsc;
	unsigned seq;
	uint32_t frames[2];         /* the rate shown: frames in the last second */
	uint32_t since;
	int count;
} pv;

static uint32_t picture[PREVIEW_W * PREVIEW_H];

/* ---- HDMI input ---- */

static lv_obj_t *card(lv_obj_t *parent, const char *label, lv_obj_t **value_row)
{
	lv_obj_t *c = ui_card(parent), *row;

	lv_obj_set_height(c, LV_PCT(100));
	lv_obj_set_flex_grow(c, 1);
	lv_obj_set_style_radius(c, 10, 0);
	lv_obj_set_style_pad_ver(c, 7, 0);
	lv_obj_set_style_pad_hor(c, 10, 0);
	ui_column(c, 2);
	ui_label(c, fonts.label, C_MUTED, 2, label);
	row = ui_box(c);
	lv_obj_set_width(row, LV_PCT(100));
	ui_row(row, 8);
	*value_row = row;
	return c;
}

static void update_input(const struct state *st);

/* The third button: Preview with a signal, Wake without one (canvas boards Hdmi and HdmiNoSignal). */
static void pressed_button(lv_event_t *e)
{
	if (hd.can_preview) {
		ui_show(SCR_HDMI_PREVIEW);
		return;
	}
	if (hd.have && ml_capture_busy(hd.last.ml_session, hd.last.ml_mode))
		return;
	if (hd.sent_at || !ui_preview_ops.wake)
		return;
	ui_preview_ops.wake();
	hd.sent_at = lv_tick_get();
	if (!hd.sent_at)
		hd.sent_at = 1;
	if (hd.have)
		update_input(&hd.last);
}

static void build_input(void)
{
	lv_obj_t *scr, *content, *head, *sig, *res, *cards, *row, *b;

	content = ui_back_screen(&scr, SCR_PANEL);
	ui_column(content, 6);

	head = ui_box(content);
	lv_obj_set_width(head, LV_PCT(100));
	ui_row(head, 10);
	lv_obj_set_flex_align(head, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	ui_label(head, fonts.title, C_INK, 0, tx(T_HDMI_INPUT));
	hd.ml_badge = ui_label(head, fonts.small, C_AMBER, 1, "");
	lv_obj_set_hidden(hd.ml_badge, true);
	sig = ui_box(head);
	ui_row(sig, 7);
	hd.signal_led = ui_led(sig, LED_OFF);
	hd.signal = ui_label(sig, fonts.label, C_SOFT, 1, "");

	res = ui_box(content);
	lv_obj_set_width(res, LV_PCT(100));
	ui_row(res, 10);
	lv_obj_set_flex_align(res, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
	hd.res_row = res;
	hd.res = ui_label(res, fonts.big, C_INK, 0, "");
	hd.hz = ui_label(res, fonts.mono16, C_MUTED, 0, "");
	lv_obj_set_style_pad_bottom(hd.hz, 7, 0);
	/* HDR, at the row's right edge (canvas board Hdmi). The same word in both languages, as on monitors. */
	hd.hdr = ui_label(res, fonts.label, C_AMBER, 2, "HDR");
	lv_obj_set_floating(hd.hdr, true);
	lv_obj_set_align(hd.hdr, LV_ALIGN_TOP_RIGHT);   /* its height is set beside "Hz", see place_hdr */
	lv_obj_set_style_border_color(hd.hdr, lv_color_hex(C_AMBER), 0);
	lv_obj_set_style_border_width(hd.hdr, 1, 0);
	lv_obj_set_style_radius(hd.hdr, 6, 0);
	lv_obj_set_style_pad_hor(hd.hdr, 8, 0);
	lv_obj_set_style_pad_ver(hd.hdr, 3, 0);
	lv_obj_set_hidden(hd.hdr, true);

	/* No signal: what it may be, or that Wake went out. */
	hd.nosig = ui_box(content);
	lv_obj_set_size(hd.nosig, LV_PCT(100), 46);
	ui_column(hd.nosig, 1);
	lv_obj_set_flex_align(hd.nosig, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
	hd.nosig_head = ui_label(hd.nosig, fonts.title, C_SOFT, 0, "");
	hd.nosig_line = ui_label(hd.nosig, fonts.body14, C_MUTED, 0, "");
	lv_obj_set_width(hd.nosig_line, LV_PCT(100));
	lv_label_set_long_mode(hd.nosig_line, LV_LABEL_LONG_MODE_DOTS);

	cards = ui_box(content);
	lv_obj_set_width(cards, LV_PCT(100));
	lv_obj_set_flex_grow(cards, 1);
	ui_row(cards, 6);
	card(cards, tx(T_WATCHING), &row);
	hd.watch_led = ui_led(row, LED_AMBER);
	hd.watching = ui_label(row, fonts.body18, C_INK, 0, "");
	card(cards, tx(T_HDMI_OUT), &row);
	hd.out = ui_label(row, fonts.body18, C_AMBER, 0, "");

	b = ui_box(cards);
	lv_obj_set_height(b, LV_PCT(100));
	lv_obj_set_flex_grow(b, 1);
	lv_obj_set_style_radius(b, 10, 0);
	lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
	ui_column(b, 2);
	lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	lv_obj_set_clickable(b, true);
	lv_obj_add_event_cb(b, pressed_button, LV_EVENT_CLICKED, NULL);
	hd.preview = b;
	hd.icon_preview = icon_create(b, ICON_PREVIEW, 22, C_ON_AMBER, 2.2f);
	hd.icon_wake = icon_create(b, ICON_WAKE, 22, C_ON_AMBER, 2.2f);
	hd.preview_label = ui_label(b, fonts.action, C_ON_AMBER, 0, tx(T_PREVIEW));

	ui_register(SCR_HDMI, scr);
}
/* The badge stands on the same line as "30 Hz": the row is as tall as the big digits, so centring it on the row
 * put it above the hertz, which sit at the bottom. Centred on the hertz text (its box less its bottom padding). */
static void place_hdr(void)
{
	int32_t text_h;

	lv_obj_update_layout(hd.res_row);
	text_h = lv_obj_get_height(hd.hz) - lv_obj_get_style_pad_bottom(hd.hz, 0);
	lv_obj_set_y(hd.hdr, lv_obj_get_y(hd.hz) + text_h / 2 - lv_obj_get_height(hd.hdr) / 2);
}


static void update_input(const struct state *st)
{
	char buf[48];
	bool on = st->hdmi_signal && st->hdmi_width > 0, sent, lit, hdr;
	uint32_t ink, now = lv_tick_get();

	/* No signal counts after 1.5 s without it, as in the app; until then the last picture stays. */
	if (on) {
		hd.off_since = 0;
		hd.was_on = true;
	} else if (hd.was_on) {
		if (!hd.off_since)
			hd.off_since = now ? now : 1;
		if (now - hd.off_since < NO_SIGNAL_MS)
			st = &hd.last;
		else
			hd.was_on = false;
		on = st->hdmi_signal && st->hdmi_width > 0;
	}

	if (st != &hd.last)
		hd.last = *st;
	hd.have = true;
	if (on || (hd.sent_at && lv_tick_get() - hd.sent_at > SENT_MS))
		hd.sent_at = 0;
	sent = hd.sent_at != 0;
	/* The word goes unknown for a second or so while the input locks again; the badge stays through it. */
	hdr = hdr_badge_update(&hd.badge, st->hdmi_color, now ? now : 1) && on;
	lv_obj_set_hidden(hd.hdr, !hdr);
	if (hdr)
		place_hdr();

	ui_led_set(hd.signal_led, on ? LED_GREEN : LED_OFF);
	lv_label_set_text(hd.signal, tx(on ? T_SIGNAL : T_NO_SIGNAL));
	if (on)
		snprintf(buf, sizeof(buf), "%d × %d", st->hdmi_width, st->hdmi_height);
	else
		snprintf(buf, sizeof(buf), "—");
	lv_label_set_text(hd.res, buf);
	if (on && st->hdmi_hz > 0)
		snprintf(buf, sizeof(buf), "%d Hz", st->hdmi_hz);
	else
		buf[0] = '\0';
	lv_label_set_text(hd.hz, buf);
	if (st->watching >= 0)
		snprintf(buf, sizeof(buf), "%d", st->watching);
	else
		snprintf(buf, sizeof(buf), "…");
	lv_label_set_text(hd.watching, buf);
	ui_led_set(hd.watch_led, st->watching > 0 ? LED_AMBER : LED_OFF);
	if (st->hdmi_out_known) {
		lv_label_set_text(hd.out, tx(st->hdmi_out_open ? T_OUT_OPEN : T_OUT_CLOSED));
		lv_obj_set_style_text_color(hd.out, lv_color_hex(st->hdmi_out_open ? C_INK : C_AMBER), 0);
	} else {
		lv_label_set_text(hd.out, "…");
	}
	/* With a signal the button opens the preview; without one it wakes the computer. */
	{
		char ml_buf[48];
		bool ml_busy = ml_capture_busy(st->ml_session, st->ml_mode);

		format_moonlight(ml_buf, sizeof(ml_buf), st, i18n_get());
		lv_label_set_text(hd.ml_badge, ml_buf);
		lv_obj_set_style_text_color(hd.ml_badge, lv_color_hex(st->ml_session ? C_AMBER : C_GREEN), 0);
		lv_obj_set_hidden(hd.ml_badge, !ml_buf[0]);
		if (ml_busy && ui_current() == SCR_HDMI_PREVIEW)
			ui_show(SCR_HDMI);
		hd.can_preview = on && !ml_busy && ui_preview_ops.want;
		lit = hd.can_preview || (!on && !ml_busy && !sent && ui_preview_ops.wake);
		ink = lit ? C_ON_AMBER : (sent || ml_busy) ? C_INK : 0x6E6A63;
		lv_obj_set_style_bg_color(hd.preview, lv_color_hex(lit ? C_AMBER : C_SELECTED), 0);
		lv_obj_set_style_text_color(hd.preview_label, lv_color_hex(ink), 0);
		lv_label_set_text(hd.preview_label, tx(ml_busy ? T_ML_BUSY : on ? T_PREVIEW : sent ? T_SENT : T_WAKE));
	}
	icon_set_color(hd.icon_preview, ink);
	icon_set_color(hd.icon_wake, ink);
	if (on) {
		lv_obj_set_hidden(hd.icon_preview, false);
		lv_obj_set_hidden(hd.icon_wake, true);
		lv_obj_set_hidden(hd.res_row, false);
		lv_obj_set_hidden(hd.nosig, true);
	} else {
		lv_obj_set_hidden(hd.icon_preview, true);
		lv_obj_set_hidden(hd.icon_wake, false);
		lv_obj_set_hidden(hd.res_row, true);
		lv_obj_set_hidden(hd.nosig, false);
		lv_label_set_text(hd.nosig_head, tx(sent ? T_WAKE_SENT : T_NO_SIGNAL_HEAD));
		lv_obj_set_style_text_color(hd.nosig_head, lv_color_hex(sent ? C_INK : C_SOFT), 0);
		lv_label_set_text(hd.nosig_line, tx(sent ? T_WAIT_IMAGE : T_NO_SIGNAL_LINE));
	}

	/* The preview's side column. */
	if (on) {
		snprintf(buf, sizeof(buf), "%d", st->hdmi_width);
		lv_label_set_text(pv.w, buf);
		snprintf(buf, sizeof(buf), "×%d", st->hdmi_height);
		lv_label_set_text(pv.h, buf);
	} else {
		lv_label_set_text(pv.w, "—");
		lv_label_set_text(pv.h, "");
	}
	if (on && st->hdmi_hz > 0)
		snprintf(buf, sizeof(buf), "%d Hz", st->hdmi_hz);
	else
		buf[0] = '\0';
	lv_label_set_text(pv.hz, buf);
}

/* ---- live preview ---- */

/* The screen is off: the overlay over the picture, with Wake (canvas board HdmiPreviewBlank). */
static void show_off(void)
{
	bool sent = pv.sent_at && lv_tick_get() - pv.sent_at < SENT_MS;
	uint32_t ink = sent ? C_INK : C_ON_AMBER;

	if (!sent)
		pv.sent_at = 0;
	lv_obj_set_hidden(pv.off, !pv.blank.blank);
	lv_label_set_text(pv.off_line, tx(sent ? T_SENT_WAITING : T_SCREEN_OFF_LINE));
	lv_label_set_text(pv.off_label, tx(sent ? T_SENT : T_WAKE));
	lv_obj_set_style_bg_color(pv.off_button, lv_color_hex(sent ? C_SELECTED : C_AMBER), 0);
	lv_obj_set_style_text_color(pv.off_label, lv_color_hex(ink), 0);
	icon_set_color(pv.off_icon, ink);
}

static void pressed_off_wake(lv_event_t *e)
{
	if (pv.sent_at || !ui_preview_ops.wake)
		return;
	ui_preview_ops.wake();
	pv.sent_at = lv_tick_get();
	if (!pv.sent_at)
		pv.sent_at = 1;
	show_off();
}

static void preview_shown(lv_event_t *e)
{
	pv.blank = (struct blank){ 0 };
	pv.luma_at = 0;
	pv.sent_at = 0;
	show_off();
	memset(picture, 0, sizeof(picture));
	lv_image_cache_drop(&pv.dsc);
	lv_obj_invalidate(pv.img);
	pv.count = 0;
	pv.since = lv_tick_get();
	pv.seq = 0;
	lv_obj_set_hidden(pv.wait, false);
	ui_led_set(pv.led, LED_OFF);
	lv_label_set_text(pv.rate, "");
	if (ui_preview_ops.want)
		ui_preview_ops.want(true);
}

static void preview_hidden(lv_event_t *e)
{
	if (ui_preview_ops.want)
		ui_preview_ops.want(false);
}

static void build_preview(void)
{
	lv_obj_t *scr = ui_screen(), *back, *side, *pic;

	lv_obj_set_style_bg_color(scr, lv_color_hex(0x000000), 0);
	ui_row(scr, 0);
	lv_obj_set_flex_align(scr, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);

	back = ui_box(scr);
	lv_obj_set_size(back, 60, SCREEN_H);
	lv_obj_set_style_bg_color(back, lv_color_hex(C_CARD), 0);
	lv_obj_set_style_bg_opa(back, LV_OPA_COVER, 0);
	lv_obj_set_style_border_color(back, lv_color_hex(C_EDGE), 0);
	lv_obj_set_style_border_width(back, 1, 0);
	lv_obj_set_style_border_side(back, LV_BORDER_SIDE_RIGHT, 0);
	ui_pressable(back);
	lv_obj_set_layout(back, LV_LAYOUT_FLEX);
	lv_obj_set_flex_align(back, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	icon_create(back, ICON_BACK, 26, C_INK, 2.2f);
	ui_go_on_click(back, SCR_HDMI);

	pv.dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
	pv.dsc.header.cf = LV_COLOR_FORMAT_XRGB8888;
	pv.dsc.header.w = PREVIEW_W;
	pv.dsc.header.h = PREVIEW_H;
	pv.dsc.header.stride = PREVIEW_W * 4;
	pv.dsc.data_size = sizeof(picture);
	pv.dsc.data = (const uint8_t *)picture;
	pic = ui_box(scr);
	lv_obj_set_size(pic, PREVIEW_W, PREVIEW_H);
	pv.img = lv_image_create(pic);
	lv_image_set_src(pv.img, &pv.dsc);
	lv_obj_set_size(pv.img, PREVIEW_W, PREVIEW_H);

	/* Over the picture while it is all black. */
	pv.off = ui_box(pic);
	lv_obj_set_size(pv.off, PREVIEW_W, PREVIEW_H);
	lv_obj_set_style_bg_color(pv.off, lv_color_hex(0x050505), 0);
	lv_obj_set_style_bg_opa(pv.off, LV_OPA_COVER, 0);
	ui_column(pv.off, 6);
	lv_obj_set_flex_align(pv.off, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	icon_create(pv.off, ICON_HDMI, 26, C_DIM, 2.0f);
	ui_label(pv.off, fonts.action, C_INK, 0, tx(T_SCREEN_OFF));
	pv.off_line = ui_label(pv.off, fonts.body14, C_MUTED, 0, "");
	lv_obj_set_width(pv.off_line, 270);
	lv_obj_set_style_text_align(pv.off_line, LV_TEXT_ALIGN_CENTER, 0);
	lv_label_set_long_mode(pv.off_line, LV_LABEL_LONG_MODE_WRAP);
	pv.off_button = ui_box(pv.off);
	lv_obj_set_height(pv.off_button, 38);
	lv_obj_set_style_pad_hor(pv.off_button, 18, 0);
	lv_obj_set_style_margin_top(pv.off_button, 4, 0);
	lv_obj_set_style_radius(pv.off_button, 10, 0);
	lv_obj_set_style_bg_opa(pv.off_button, LV_OPA_COVER, 0);
	lv_obj_set_width(pv.off_button, LV_SIZE_CONTENT);
	ui_row(pv.off_button, 8);
	lv_obj_set_clickable(pv.off_button, true);
	lv_obj_set_ext_click_area(pv.off_button, 6);
	lv_obj_add_event_cb(pv.off_button, pressed_off_wake, LV_EVENT_CLICKED, NULL);
	pv.off_icon = icon_create(pv.off_button, ICON_WAKE, 18, C_ON_AMBER, 2.2f);
	pv.off_label = ui_label(pv.off_button, fonts.action, C_ON_AMBER, 0, "");
	show_off();

	side = ui_box(scr);
	lv_obj_set_height(side, SCREEN_H);
	lv_obj_set_flex_grow(side, 1);
	lv_obj_set_style_bg_color(side, lv_color_hex(C_GROUND), 0);
	lv_obj_set_style_bg_opa(side, LV_OPA_COVER, 0);
	lv_obj_set_style_pad_ver(side, 12, 0);
	lv_obj_set_style_pad_hor(side, 4, 0);
	ui_column(side, 4);
	lv_obj_set_flex_align(side, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	pv.led = ui_led(side, LED_OFF);
	lv_obj_set_size(pv.led, 7, 7);
	ui_label(side, fonts.tiny, C_AMBER, 1, tx(T_LIVE));
	pv.rate = ui_label(side, fonts.mono12, C_MUTED, 0, "");
	lv_obj_set_flex_grow(ui_box(side), 1);
	ui_label(side, fonts.small, C_DIM, 1, tx(T_INPUT));
	pv.w = ui_label(side, fonts.mono14, C_INK, 0, "");
	pv.h = ui_label(side, fonts.mono14, C_INK, 0, "");
	pv.hz = ui_label(side, fonts.mono14, C_MUTED, 0, "");

	/* Before the first frame: a spinner over black, above the rest (canvas board HdmiPreview, waiting). */
	pv.wait = ui_box(pic);
	lv_obj_set_size(pv.wait, PREVIEW_W, PREVIEW_H);
	lv_obj_set_floating(pv.wait, true);
	lv_obj_set_pos(pv.wait, 0, 0);
	lv_obj_set_style_bg_color(pv.wait, lv_color_hex(0x000000), 0);
	lv_obj_set_style_bg_opa(pv.wait, LV_OPA_COVER, 0);
	ui_column(pv.wait, 10);
	lv_obj_set_flex_align(pv.wait, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	ui_spinner(pv.wait, 36, 4);
	ui_label(pv.wait, fonts.body15, C_MUTED, 0, tx(T_WAIT_IMAGE));

	lv_obj_add_event_cb(scr, preview_shown, LV_EVENT_SCREEN_LOAD_START, NULL);
	lv_obj_add_event_cb(scr, preview_hidden, LV_EVENT_SCREEN_UNLOAD_START, NULL);
	ui_register(SCR_HDMI_PREVIEW, scr);
}

void hdmi_tick(void)
{
	char buf[16];
	uint32_t now;

	if (ui_current() != SCR_HDMI_PREVIEW || !ui_preview_ops.take)
		return;
	now = lv_tick_get();
	if (ui_preview_ops.take(picture, &pv.seq)) {
		lv_obj_set_hidden(pv.wait, true);
		lv_image_cache_drop(&pv.dsc);
		lv_obj_invalidate(pv.img);
		ui_led_set(pv.led, LED_GREEN);
		pv.count++;
		/* One luma sample a second, as the app takes them. */
		if (!pv.luma_at || now - pv.luma_at >= LUMA_EVERY_MS) {
			int mean, peak;
			bool was = pv.blank.blank;

			pv.luma_at = now ? now : 1;
			picture_luma(picture, PREVIEW_W, PREVIEW_H, 8, &mean, &peak);
			if (blank_sample(&pv.blank, mean, peak) != was)
				show_off();
		}
	}
	if (pv.sent_at && now - pv.sent_at >= SENT_MS)
		show_off();
	if (now - pv.since >= 2000) {
		/* Frames a second over the last 2 s, the rate the screen actually gets. */
		snprintf(buf, sizeof(buf), "%d fps", (pv.count + 1) / 2);
		lv_label_set_text(pv.rate, pv.count ? buf : "");
		if (!pv.count)
			ui_led_set(pv.led, LED_OFF);
		pv.count = 0;
		pv.since = now;
	}
}

void hdmi_build(void)
{
	build_preview();
	build_input();
}

void hdmi_update(const struct state *st)
{
	update_input(st);
}
