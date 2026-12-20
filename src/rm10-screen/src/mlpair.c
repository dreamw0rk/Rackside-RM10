/* Moonlight pairing PIN entry screen, following lock.c's 456x180 keypad layout. */
#include <stdio.h>
#include <string.h>

#include "icons.h"
#include "ui.h"

struct ui_ml_ops ui_ml_ops;

static struct ml_pair pair;
static unsigned dismissed_seq, sent_seq, prev_seq;
static char typed[PIN_LEN + 1];

static struct {
	lv_obj_t *left, *title, *ip, *code;
} mp;

static void clear_typed(void)
{
	memset(typed, 0, sizeof(typed));
}

static bool entering(void)
{
	enum screen_id cur = ui_current();

	return cur == SCR_KEYBOARD || cur == SCR_JOINING || cur == SCR_WEB_CODE ||
	       (cur == SCR_LOCK && !ui_locked()) || (cur == SCR_UPDATE && update_holding()) ||
	       (cur == SCR_WEB_ACCESS && web_access_holding());
}

static bool covered(enum screen_id cur)
{
	return cur == SCR_BOOTING || cur == SCR_ERROR || cur == SCR_RESET;
}

static enum ml_pair_view view_now(void)
{
	return ml_pair_view_of(&pair, boot_seconds(), ui_locked(), entering(), dismissed_seq);
}

bool mlpair_active(void)
{
	enum ml_pair_view v = view_now();

	return v == MLP_PROMPT || v == MLP_NOTE;
}

static void refresh(void)
{
	char left[16], code[16];
	int i, n;

	if (!mp.code)
		return;
	n = ml_pair_left(&pair, boot_seconds());
	if (n > 0)
		snprintf(left, sizeof(left), "%d s", n);
	else
		left[0] = '\0';
	lv_label_set_text(mp.left, left);
	lv_label_set_text(mp.ip, pair.ip[0] ? pair.ip : "");
	if (sent_seq && sent_seq == pair.seq) {
		lv_label_set_text(mp.title, tx(T_ML_PAIR_SENT));
		lv_label_set_text(mp.code, "----");
		return;
	}
	lv_label_set_text(mp.title, tx(T_ML_PAIR_TITLE));
	for (i = 0; i < PIN_LEN; i++) {
		code[i * 2] = typed[i] ? typed[i] : '_';
		code[i * 2 + 1] = i + 1 < PIN_LEN ? ' ' : '\0';
	}
	lv_label_set_text(mp.code, code);
}

static void tapped_back(lv_event_t *e)
{
	if (pair.pending && pair.seq)
		dismissed_seq = pair.seq;
	clear_typed();
	ui_show(ui_home());
}

static void submit(void)
{
	if (!pair.pending || !pair.seq || strlen(typed) != PIN_LEN || !ui_ml_ops.submit_pin)
		return;
	if (ui_ml_ops.submit_pin(pair.seq, pair.id, typed))
		sent_seq = pair.seq;
	clear_typed();
	refresh();
}

static void key(lv_event_t *e)
{
	intptr_t k = (intptr_t)lv_event_get_user_data(e);
	size_t n = strlen(typed);

	if (sent_seq && sent_seq == pair.seq)
		return;
	if (k == 'D') {
		if (n)
			typed[n - 1] = '\0';
	} else if (k == 'K') {
		submit();
		return;
	} else if (n < PIN_LEN) {
		typed[n] = (char)k;
	}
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

void mlpair_update(const struct state *st)
{
	enum ml_pair_view v;
	enum screen_id cur = ui_current();
	bool live;

	pair = st->ml_pair;
	live = pair.pending && pair.seq && ml_pair_left(&pair, boot_seconds()) > 0;
	if (!live || pair.seq != prev_seq) {
		if (ui_ml_ops.clear_pin && (prev_seq || sent_seq))
			ui_ml_ops.clear_pin();
		if (pair.seq != prev_seq) {
			clear_typed();
			dismissed_seq = 0;
			sent_seq = 0;
		}
		if (!live) {
			dismissed_seq = 0;
			sent_seq = 0;
			clear_typed();
		}
		prev_seq = live ? pair.seq : 0;
	}
	v = view_now();
	lock_ml_note(v == MLP_NOTE);
	if (v == MLP_PROMPT && cur != SCR_ML_PAIR && !covered(cur))
		ui_show(SCR_ML_PAIR);
	else if (v != MLP_PROMPT && cur == SCR_ML_PAIR)
		ui_show(ui_home());
	main_ml_chip(ui_current() != SCR_ML_PAIR && live && !ui_locked());
	refresh();
}

bool mlpair_home(void)
{
	return view_now() == MLP_PROMPT;
}

void mlpair_open(void)
{
	if (!pair.pending || !pair.seq || !ml_pair_left(&pair, boot_seconds()) || ui_locked())
		return;
	dismissed_seq = 0;
	refresh();
	ui_show(SCR_ML_PAIR);
}

void mlpair_build(void)
{
	static int32_t cols[] = { LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_FR(1),
				  LV_GRID_FR(1), LV_GRID_TEMPLATE_LAST };
	static int32_t rows[] = { LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_TEMPLATE_LAST };
	static const char digits[] = "1234567890";
	lv_obj_t *scr = ui_screen(), *left, *head, *back, *tag, *grid;
	char d[2] = "";
	int i;

	lv_obj_set_style_pad_all(scr, 6, 0);
	ui_row(scr, 6);
	lv_obj_set_flex_align(scr, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

	left = ui_box(scr);
	lv_obj_set_size(left, 132, LV_PCT(100));
	ui_column(left, 6);
	lv_obj_set_flex_align(left, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

	head = ui_box(left);
	lv_obj_set_width(head, LV_PCT(100));
	ui_row(head, 6);
	lv_obj_set_flex_align(head, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	back = ui_box(head);
	lv_obj_set_size(back, 32, 28);
	lv_obj_set_style_radius(back, 6, 0);
	ui_pressable(back);
	lv_obj_set_layout(back, LV_LAYOUT_FLEX);
	lv_obj_set_flex_align(back, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	lv_obj_set_clickable(back, true);
	lv_obj_add_event_cb(back, tapped_back, LV_EVENT_CLICKED, NULL);
	icon_create(back, ICON_BACK, 20, C_INK, 2);
	mp.left = ui_label(head, fonts.mono12, C_MUTED, 0, "");

	tag = ui_label(left, fonts.tiny, C_ON_AMBER, 1, tx(T_ML_PAIR_TAG));
	lv_obj_set_style_bg_color(tag, lv_color_hex(C_AMBER), 0);
	lv_obj_set_style_bg_opa(tag, LV_OPA_COVER, 0);
	lv_obj_set_style_radius(tag, 3, 0);
	lv_obj_set_style_pad_ver(tag, 2, 0);
	lv_obj_set_style_pad_hor(tag, 6, 0);

	mp.title = ui_label(left, fonts.pin_title, C_INK, 0, tx(T_ML_PAIR_TITLE));
	mp.ip = ui_label(left, fonts.mono12, C_MUTED, 0, "");
	lv_obj_set_width(mp.ip, 128);
	lv_obj_set_style_text_align(mp.ip, LV_TEXT_ALIGN_CENTER, 0);
	lv_label_set_long_mode(mp.ip, LV_LABEL_LONG_MODE_DOTS);
	mp.code = ui_label(left, fonts.mono20, C_AMBER, 2, "_ _ _ _");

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

	refresh();
	ui_register(SCR_ML_PAIR, scr);
}
