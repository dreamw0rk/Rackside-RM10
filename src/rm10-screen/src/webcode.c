/* A web request for root, as the canvas frame WebCode draws it: the page asked to add an SSH key or install an
 * image that is not verified, and the person at the device reads the code here and types it on that page.
 * The code comes from root's request file (webreq.c); it is never printed or logged. Locked, the code is not
 * shown: the PIN pad says a request waits (lock.c). */
#include <stdio.h>
#include <string.h>

#include "ui.h"

struct ui_web_ops ui_web_ops;

/* What the words column leaves next to the 44 px code, in px (the frame: 424 wide, the code 190, a 16 gap). */
#define TITLE_W 218

static struct {
	lv_obj_t *left, *title, *code, *subject, *comment;
} wc;
static struct web_request req;      /* kind WEB_NONE: none */
static bool filled;                 /* the labels hold this request */
static char refused[17];            /* the request refused here: hidden until another one comes */
static char later[17];              /* "Later" here: its code is hidden, the request lives on */
static char shown[17];              /* the request whose code screen has been in front once: it does not come again */
static char known[17];              /* the request WEB_AWAKE_S counts from */
static double known_since;
static struct web_pace pace;        /* what the web may ask of the screen: backoff and hourly caps */
static char prev[17];               /* the last request seen, to learn how it ended */
static char ended[17];              /* a request that vanished: looked for as "done" in root's status for a while */
static double ended_until;
static double lit_last;             /* the last second charged to the lit cap */
#define ENDED_WAIT_S 10             /* root removes the request, then writes "done": a moment between the two */

/* Screens where a PIN or a Wi-Fi password is typed (or a join runs): a request waits until they are left. */
static bool entering(void)
{
	enum screen_id cur = ui_current();

	return cur == SCR_KEYBOARD || cur == SCR_JOINING || cur == SCR_ML_PAIR ||
	       (cur == SCR_LOCK && !ui_locked()) ||
	       (cur == SCR_UPDATE && update_holding()) ||  /* a hold on Install is never cut by a pull-forward */
	       (cur == SCR_WEB_ACCESS && web_access_holding());
}

/* Screens that show before anyone could read a code, or that nothing may cover. */
static bool covered(enum screen_id cur)
{
	return cur == SCR_BOOTING || cur == SCR_ERROR || cur == SCR_RESET;
}

enum web_view webcode_view(void)
{
	return web_view_hide(web_view_of(&req, boot_seconds(), ui_locked(), entering(), refused), &req, later);
}

/* Lit for the first minutes of a request, not for as long as it lives: a web page could otherwise keep the panel
 * on by asking again and again. Later, the screen sleeps as usual; the lock still says a request waits. After Later
 * or Refuse a new request does not light it for a backoff, and never more than WEB_LIT_PER_HOUR seconds an hour. */
bool webcode_active(void)
{
	enum web_view v = webcode_view();
	double now = boot_seconds();

	if (!((v == WEB_VIEW_CODE || v == WEB_VIEW_NOTE) && web_keeps_awake(known_since, now) &&
	      web_pace_lit_ok(&pace, now)))
		return false;
	web_pace_lit(&pace, now, lit_last > 0 && now - lit_last < 3 ? now - lit_last : 1);
	lit_last = now;
	return true;
}

/* The title is one line in the frame. "Instalar sem verificação?" does not fit at 22 px next to the code, so it
 * steps down (19, then 17 px) until it does. */
static void fit_title(void)
{
	const lv_font_t *sizes[] = { fonts.title, fonts.pin_title, fonts.action };
	lv_point_t size;
	size_t i;

	for (i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
		lv_text_get_size(&size, lv_label_get_text(wc.title), sizes[i], 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
		if (size.x <= TITLE_W || i == sizeof(sizes) / sizeof(sizes[0]) - 1)
			break;
	}
	lv_obj_set_style_text_font(wc.title, sizes[i], 0);
}

static void wipe(void)
{
	if (!wc.code || !filled)
		return;
	lv_label_set_text(wc.code, "");
	lv_label_set_text(wc.subject, "");
	lv_label_set_text(wc.comment, "");
	filled = false;
}

static void fill(void)
{
	char buf[128];

	if (!wc.code || req.kind == WEB_NONE || filled)
		return;
	filled = true;
	lv_label_set_text(wc.title, tx(req.kind == WEB_SSH_KEY ? T_WEB_ADD_KEY : T_WEB_INSTALL));
	fit_title();
	format_code(buf, sizeof(buf), req.code);
	lv_label_set_text(wc.code, buf);
	web_subject(buf, sizeof(buf), &req);
	lv_label_set_text(wc.subject, buf);
	web_comment(buf, sizeof(buf), &req);
	lv_label_set_text(wc.comment, buf);
	lv_obj_set_hidden(wc.comment, !buf[0]);
	memset(buf, 0, sizeof(buf));
}

static void tick_left(void)
{
	char buf[16];

	if (!wc.left || req.kind == WEB_NONE)
		return;
	format_left(buf, sizeof(buf), web_left(&req, boot_seconds()));
	lv_label_set_text(wc.left, buf);
}

/* A request that vanished was used when root's status says "done" for it; refused, expired or replaced is not. */
static void learn_end(const struct web_request *now_req)
{
	double now = boot_seconds();

	if (now_req->kind != WEB_NONE) {
		snprintf(prev, sizeof(prev), "%s", now_req->id);
		ended[0] = '\0';
	} else if (prev[0]) {
		if (!web_is_own(prev) && strcmp(prev, refused)) {
			snprintf(ended, sizeof(ended), "%s", prev);
			ended_until = now + ENDED_WAIT_S;
		}
		prev[0] = '\0';
	}
	if (ended[0] && (now > ended_until || (ui_web_ops.used && ui_web_ops.used(ended)))) {
		if (now <= ended_until)
			web_pace_reset(&pace);   /* A used code starts the backoff over */
		ended[0] = '\0';
	}
}

void webcode_update(const struct wifi_view *v)
{
	enum web_view view;
	enum screen_id cur = ui_current();
	double now = boot_seconds();
	bool changed = req.kind != v->web.kind || strcmp(req.id, v->web.id) || strcmp(req.code, v->web.code) ||
		       strcmp(req.fingerprint, v->web.fingerprint) || strcmp(req.comment, v->web.comment) ||
		       strcmp(req.sha256, v->web.sha256) || req.size != v->web.size;

	req = v->web;
	learn_end(&req);
	if (req.kind != WEB_NONE && strcmp(known, req.id)) {
		snprintf(known, sizeof(known), "%s", req.id);
		known_since = boot_seconds();
	}
	if (changed)
		filled = false;
	view = webcode_view();
	/* The code is on a label only while it may be shown: locked, or with no request, it is wiped. */
	if (view == WEB_VIEW_CODE)
		fill();
	else
		wipe();
	tick_left();
	lock_web_note(view == WEB_VIEW_NOTE);
	/* In front, but never over a PIN, a password or the screens before the first look, and not while the backoff
	 * or the hourly cap says no (the chip on the home screen tells the person a request waits). */
	if (view == WEB_VIEW_CODE && cur != SCR_WEB_CODE && !covered(cur) && strcmp(shown, req.id) &&
	    web_pace_pull_ok(&pace, now))
		ui_show(SCR_WEB_CODE);  /* Once per request: the person may leave it, and it does not come back */
	else if (view != WEB_VIEW_CODE && cur == SCR_WEB_CODE)
		ui_show(ui_home());
	if (ui_current() == SCR_WEB_CODE && strcmp(shown, req.id)) {
		web_pace_pulled(&pace, now);
		snprintf(shown, sizeof(shown), "%s", req.id);
	}
	main_web_chip(ui_current() != SCR_WEB_CODE && web_chip_visible(&req, now, ui_locked(), refused));
}

void webcode_pace_forget(void)
{
	memset(&pace, 0, sizeof(pace));
	shown[0] = later[0] = refused[0] = '\0';
}

/* The chip's tap: the code of the request that waits, as the person asked for it. It is not a pull, so it does
 * not count against the hourly cap, and it starts the backoff over. */
void webcode_open(void)
{
	if (!web_chip_visible(&req, boot_seconds(), ui_locked(), refused))
		return;
	later[0] = '\0';
	web_pace_reset(&pace);
	snprintf(shown, sizeof(shown), "%s", req.id);
	filled = false;
	fill();
	ui_show(SCR_WEB_CODE);
}

/* Setup.c's ui_home: the code while a request waits that has not been in front yet, and the screen is unlocked. */
bool webcode_home(void)
{
	bool show = webcode_view() == WEB_VIEW_CODE && strcmp(shown, req.id) && web_pace_pull_ok(&pace, boot_seconds());

	/* Just unlocked: the screen loads before the next update, so it has its text already. */
	if (show)
		fill();
	return show;
}

static void refuse(lv_event_t *e)
{
	/* Hidden at once, even if the helper is slow: the page shows the end when root has dropped it. */
	snprintf(refused, sizeof(refused), "%s", req.id);
	web_pace_dismiss(&pace, boot_seconds());
	if (ui_web_ops.refuse)
		ui_web_ops.refuse(req.id);
	ui_show(ui_home());
}

/* Not Refuse: the request keeps its time and the page can still use it. Only this screen goes back. */
static void postpone(lv_event_t *e)
{
	snprintf(later, sizeof(later), "%s", req.id);
	web_pace_dismiss(&pace, boot_seconds());
	wipe();
	ui_show(ui_home());
}

/* The frame's button: 44 high, a card with a hairline, the label in Space Grotesk 16. */
static void button(lv_obj_t *parent, enum text label, lv_event_cb_t cb)
{
	lv_obj_t *b = ui_box(parent);

	lv_obj_set_height(b, 44);
	lv_obj_set_style_min_width(b, 80, 0);
	lv_obj_set_style_pad_hor(b, 12, 0);
	lv_obj_set_style_radius(b, 10, 0);
	lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
	lv_obj_set_style_bg_color(b, lv_color_hex(C_CARD), 0);
	lv_obj_set_style_bg_color(b, lv_color_hex(0x22201E), LV_STATE_PRESSED);
	lv_obj_set_style_border_color(b, lv_color_hex(C_EDGE), 0);
	lv_obj_set_style_border_width(b, 1, 0);
	lv_obj_set_layout(b, LV_LAYOUT_FLEX);
	lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	lv_obj_set_clickable(b, true);
	lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
	ui_label(b, fonts.grotesk16, C_INK, 0, tx(label));
}

void webcode_build(void)
{
	lv_obj_t *scr = ui_screen(), *top, *tag, *mid, *words, *text, *bottom, *lines, *buttons;

	lv_obj_set_style_pad_ver(scr, 12, 0);
	lv_obj_set_style_pad_hor(scr, 16, 0);
	ui_column(scr, 6);

	top = ui_box(scr);
	lv_obj_set_width(top, LV_PCT(100));
	ui_row(top, 10);
	lv_obj_set_flex_align(top, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	tag = ui_label(top, fonts.label, C_ON_AMBER, 2, tx(T_WEB_REQUEST));
	lv_obj_set_style_bg_color(tag, lv_color_hex(C_AMBER), 0);
	lv_obj_set_style_bg_opa(tag, LV_OPA_COVER, 0);
	lv_obj_set_style_radius(tag, 3, 0);
	lv_obj_set_style_pad_ver(tag, 2, 0);
	lv_obj_set_style_pad_hor(tag, 8, 0);
	wc.left = ui_label(top, fonts.mono14, C_MUTED, 0, "");

	mid = ui_box(scr);
	lv_obj_set_width(mid, LV_PCT(100));
	lv_obj_set_flex_grow(mid, 1);
	ui_row(mid, 16);
	lv_obj_set_flex_align(mid, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	words = ui_box(mid);
	lv_obj_set_flex_grow(words, 1);
	ui_column(words, 4);
	wc.title = ui_label(words, fonts.title, C_INK, 0, "");
	text = ui_label(words, fonts.body15, C_MUTED, 0, tx(T_WEB_CODE_TEXT));
	lv_obj_set_width(text, 210);
	lv_label_set_long_mode(text, LV_LABEL_LONG_MODE_WRAP);
	wc.code = ui_label(mid, fonts.code, C_AMBER, 2, "");

	bottom = ui_box(scr);
	lv_obj_set_width(bottom, LV_PCT(100));
	ui_row(bottom, 12);
	lv_obj_set_flex_align(bottom, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	/* The frame has one line cut with an ellipsis. The fingerprint (or the image's hash) is never cut, and the
	 * key's comment, which a stranger could make long, gets a line of its own, cut at the end. */
	lines = ui_box(bottom);
	lv_obj_set_flex_grow(lines, 1);
	lv_obj_set_style_min_width(lines, 0, 0);
	ui_column(lines, 2);
	wc.subject = ui_label(lines, fonts.mono14, C_SOFT, 0, "");
	lv_obj_set_width(wc.subject, LV_PCT(100));
	lv_label_set_long_mode(wc.subject, LV_LABEL_LONG_MODE_WRAP);   /* The image's line may take two */
	wc.comment = ui_label(lines, fonts.mono14, C_MUTED, 0, "");
	lv_obj_set_width(wc.comment, LV_PCT(100));
	lv_obj_set_height(wc.comment, lv_font_get_line_height(fonts.mono14));
	lv_label_set_long_mode(wc.comment, LV_LABEL_LONG_MODE_DOTS);

	buttons = ui_box(bottom);
	ui_row(buttons, 8);
	lv_obj_set_flex_align(buttons, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	button(buttons, T_WEB_LATER, postpone);
	button(buttons, T_WEB_REFUSE, refuse);

	ui_register(SCR_WEB_CODE, scr);
	filled = false;
	if (webcode_view() == WEB_VIEW_CODE)
		fill();
	tick_left();
}
