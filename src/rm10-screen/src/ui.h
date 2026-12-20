/* Screens of the front screen app, in the look of the app's design system ("rack panel"). */
#pragma once

#include "lvgl.h"
#include "i18n.h"
#include "icons.h"
#include "logic.h"
#include "settings.h"

/* Design tokens */
#define C_GROUND 0x121110
#define C_CARD 0x1B1A18
#define C_EDGE 0x2A2824
#define C_SELECTED 0x25231F
#define C_RACK 0x201E1B
#define C_RACK_EDGE 0x34312C
#define C_SCREW 0x45413B
#define C_INK 0xEDE9E3
#define C_SOFT 0xCFCAC2
#define C_MUTED 0xA8A39A
#define C_DIM 0x8F8A82
#define C_AMBER 0xF5A524
#define C_ON_AMBER 0x1A1305
#define C_GREEN 0x5BD68A
#define C_RED 0xFF8A7D
#define C_OFF 0x3A3631
#define C_LINE 0x2F2C28      /* rack ears and the status strip */
#define C_STRIP 0x171614

enum screen_id {
	SCR_BOOTING,
	SCR_MAIN,
	SCR_PANEL,
	SCR_DEVICE,
	SCR_ERROR,
	SCR_OFFLINE,
	SCR_WIFI,
	SCR_KEYBOARD,
	SCR_JOINING,
	SCR_JOINED,
	SCR_JOIN_FAILED,
	SCR_HDMI,
	SCR_HDMI_PREVIEW,
	SCR_CREDITS,
	SCR_DISPLAY,
	SCR_NETWORK,
	SCR_LOCK,
	SCR_ACCESS,
	SCR_TIMEZONE,
	SCR_SETUP_CODE,
	SCR_RESET,
	SCR_PHONE,
	SCR_UPDATE,
	SCR_WEB_CODE,
	SCR_WEB_ACCESS,
	SCR_BUTTON_RECOVERY,
	SCR_FORGOT_PIN,
	SCR_ML_PAIR,
	SCR_COUNT
};

enum led { LED_OFF, LED_GREEN, LED_AMBER, LED_RED };

struct fonts {
	lv_font_t *clock;      /* Space Grotesk 80 */
	lv_font_t *title;      /* Space Grotesk 22 */
	lv_font_t *label;      /* JetBrains Mono 13 semibold, capital labels and tapes */
	lv_font_t *small;      /* JetBrains Mono 12 semibold */
	lv_font_t *mono13;
	lv_font_t *mono14;
	lv_font_t *mono16;
	lv_font_t *body13;     /* Inter 13, the Access rows' detail */
	lv_font_t *body14;     /* Inter 14 */
	lv_font_t *body15;
	lv_font_t *body16;     /* Inter 16 medium, tiles */
	lv_font_t *body17;     /* Inter 17 medium, values */
	lv_font_t *button;     /* Inter 16 semibold */
	lv_font_t *action;     /* Space Grotesk 17, big buttons */
	lv_font_t *key;        /* JetBrains Mono 19, keyboard */
	lv_font_t *mono20;     /* JetBrains Mono 20 semibold, addresses */
	lv_font_t *big;        /* Space Grotesk 42, the input resolution */
	lv_font_t *tiny;       /* JetBrains Mono 11 semibold, the LIVE label */
	lv_font_t *mono12;
	lv_font_t *body18;     /* Inter 18 medium */
	lv_font_t *mono18;     /* JetBrains Mono 18, Network addresses */
	lv_font_t *pin;        /* Space Grotesk 26, PIN keys */
	lv_font_t *pin_title;
	lv_font_t *code;       /* JetBrains Mono 44 semibold, the setup code */
	lv_font_t *mono15;  /* Space Grotesk 19, the PIN pad's title */
	lv_font_t *mono14_bold;
	lv_font_t *grotesk16;    /* Space Grotesk 16, the Refuse button */
	lv_font_t *mono18_bold;  /* JetBrains Mono 18 semibold, the button recovery counters */
	lv_font_t *mono16_bold;  /* JetBrains Mono 16 semibold, the setup by phone's name and password */
};

extern struct fonts fonts;

/* Loads the fonts from dir; false if one is missing. */
bool ui_load_fonts(const char *dir);
/* Builds every screen and shows first. */
void ui_init(enum screen_id first);
/* Builds every screen again in the language set, staying on the same one. */
void ui_rebuild(void);
void ui_show(enum screen_id id);
enum screen_id ui_current(void);
/* Puts st on the screens. */
void ui_update(const struct state *st);
/* Error screen text, for the hardware fault the system reports. */
void ui_set_error(const char *part, const char *title, const char *text);

/* Wi-Fi setup actions (device: the extras API; simulator: nothing). */
struct ui_wifi_ops {
	void (*scan)(void);
	void (*connect)(const char *ssid, const char *password);
	void (*join_saved)(int id, const char *ssid);
};
extern struct ui_wifi_ops ui_wifi_ops;
/* Puts the Wi-Fi setup's state on its screens, and moves on when a join ends. */
void ui_wifi_update(const struct wifi_view *v);
/* The screen to go home to: the setup code while the web waits for it, else the clock, or No network
 * without an address. */
enum screen_id ui_home(void);

/* The live HDMI picture (device: preview.c; simulator: a test picture). */
struct ui_preview_ops {
	void (*wake)(void);     /* moves the mouse a little and presses Shift */
	void (*want)(bool on);
	bool (*take)(uint32_t *dst, unsigned *seq);
};
extern struct ui_preview_ops ui_preview_ops;
/* The HDMI input screens (hdmi.c), built and updated with the others; tick runs every frame while shown. */
void hdmi_build(void);
void hdmi_update(const struct state *st);
void hdmi_tick(void);
/* Credits (credits.c): the list comes from path, made by the image build. */
void credits_build(const char *path);
void credits_update(const struct state *st);
extern const char *ui_credits_path;
/* Display (display.c): light, sleep time and language. change runs as the person changes something;
 * save is false while the light slider is still being dragged. */
struct ui_display_ops {
	/* False when save was asked and the file could not be written. */
	bool (*change)(const struct settings *s, bool save);
};
extern struct ui_display_ops ui_display_ops;
void display_build(void);
/* Network (network.c): online or not, the name to open, cable and Wi-Fi rows, and the Wi-Fi and By phone
 * buttons, in the layout of No network. */
void network_build(void);
void network_update(const struct state *st);
void network_wifi_update(const struct wifi_view *v);
/* Pieces of No network (setup.c) that Network shares: the LED and caps tag row, the wrapped muted text,
 * the big button (primary: amber), and the Wi-Fi list opened from a screen its back returns to. */
lv_obj_t *net_tag_row(lv_obj_t *parent, enum led led, const char *text, lv_obj_t **led_out);
lv_obj_t *net_paragraph(lv_obj_t *parent, const char *text);
lv_obj_t *net_button(lv_obj_t *parent, bool primary, enum icon icon, int icon_size, const char *text);
void setup_open_wifi(enum screen_id back);
/* The settings in use, shown on the screen. */
void display_set(const struct settings *s);
const struct settings *ui_settings(void);
bool ui_settings_change(const struct settings *s, bool save);
/* Lock (lock.c). Locked, ui_show only shows the PIN pad (and Booting, Error). */
void ui_lock(bool on);
bool ui_locked(void);
void lock_build(void);
/* Locks now, if there is a PIN. */
void lock_engage(void);
/* Asks for a new PIN twice, then goes to back_to. */
void lock_new_pin(enum screen_id back_to);
/* Access (access.c): SSH, the serial console and virtual media; the switches work only with a PIN set (the screen is then
 * locked when away). */
struct ui_access_ops {
	void (*set_ssh)(bool on);
	void (*set_serial)(bool on);
	void (*set_media)(bool on);
};
extern struct ui_access_ops ui_access_ops;
void access_build(void);
void access_update(const struct wifi_view *v);
/* Time zone (timezone.c): the list comes from the extras, asked for when the screen opens. */
struct ui_tz_ops {
	void (*want_zones)(void);
	int (*zones)(struct tz_zone *out, int max);
	void (*set)(const char *zone);
};
extern struct ui_tz_ops ui_tz_ops;
void timezone_build(void);
void timezone_update(const struct wifi_view *v);
/* The first web password's code (setupcode.c), shown while the setup page waits for it. */
void setup_code_build(void);
void setup_code_update(const struct wifi_view *v);
void setup_code_address(const char *address);
/* A web request for root (webcode.c): its code in front, as the canvas frame WebCode draws it. The request comes
 * with the view (wifi_view.web, from the file webreq.c reads). Refuse drops it through ops.refuse (device: root's
 * helper, on a thread of its own). Locked, the code is not shown: the PIN pad gets one line (lock_web_note). */
struct ui_web_ops {
	void (*refuse)(const char *id);
	/* The request of this id was used: root's status file says "done" (a used code starts the backoff over). */
	bool (*used)(const char *id);
};
extern struct ui_web_ops ui_web_ops;
void webcode_build(void);
void webcode_update(const struct wifi_view *v);
enum web_view webcode_view(void);
/* The code or the locked note is up: keep the panel awake. */
bool webcode_active(void);
/* ui_home: the code while a request waits and the screen is unlocked. */
bool webcode_home(void);
/* The amber chip on the home screen (screens.c): a request is live but not in front. A tap opens its code screen
 * (webcode_open), and starts the backoff over. */
void main_web_chip(bool on);
void webcode_open(void);
/* The simulator draws many requests in a row: forget the caps and the backoff between pictures. */
void webcode_pace_forget(void);
void lock_web_note(bool on);
/* Factory reset (reset.c): the countdown while the reset button is held, over everything, the PIN pad
 * included. held_ms 10 s and more: erasing. */
#define RESET_HOLD_MS 10000
void reset_build(void);
void reset_update(uint32_t held_ms);
/* The reset did not finish (logic.h, reset_gave_up): say to power-cycle the device. */
void reset_stuck(void);
/* The last factory reset left a password or key behind (reset-incomplete, written by factory-reset): shown
 * for the first RESET_INCOMPLETE_MS of each start, until a reset completes. */
void reset_incomplete(void);
/* The setup by phone (phone.c), as the canvas boards SetupWifi and SetupPage draw it: step 1 shows the
 * device's own Wi-Fi as a QR code with its name and password; once a phone joined, step 2 shows the page's.
 * The close strip stops it. */
struct ui_phone_ops {
	void (*set)(bool on);
};
extern struct ui_phone_ops ui_phone_ops;
void phone_build(void);
void phone_update(const struct wifi_view *v);
/* Starts the own Wi-Fi and shows step 1; closing goes back to back_to. */
void phone_open(enum screen_id back_to);
/* Leaves the phone screens for where they were opened from. */
void phone_leave(void);
/* The Display screen's TIME ZONE row; zone NULL while unknown. */
void display_tz(const char *zone, int offset);
void panel_access_led(bool on);
/* Software update (update.c), the canvas board Update: Device's System cell opens it. Install is held 2 s;
 * the amber marks on Menu's Device tile and Device's System cell show a newer release. */
struct ui_update_ops {
	void (*check)(void);
	void (*apply)(bool unsigned_ok);
	void (*cancel)(void);
};
extern struct ui_update_ops ui_update_ops;
void update_build(void);
void update_refresh(const struct wifi_view *v);
void panel_update_led(bool on);
void device_update_mark(bool on);
/* A hold on Install or Cancel is in progress: nothing may come in front of it. */
bool update_holding(void);

/* Web access (webaccess.c), the canvas board WebAccess: Device's WEB row opens it. Holding the button 2 s starts
 * the web reset (device: sudo systemctl --no-block start rm10-web-reset.service; the reset runs as root and
 * writes its progress to a file, which main reads every second and gives to web_access_status). start returns
 * false when the command did not start. */
struct ui_web_reset_ops {
	bool (*start)(void);
};
extern struct ui_web_reset_ops ui_web_reset_ops;
void web_access_build(void);
void web_access_address(const char *address);
void web_access_status(const struct web_reset_view *v);
/* A hold is in progress: a web request must not come in front of it. */
bool web_access_holding(void);
/* Holding, resetting, or a result not yet 30 s old: the screen (when it is the one shown) does not go home or to sleep. */
bool web_access_busy(void);
/* Simulator: draws a state (pct of the hold when holding). */
void web_access_sim(enum web_reset_state state, int pct, bool no_password);

/* Button recovery (btnrec.c), the canvas board ButtonRecovery: the reset button pressed 3 times opened a window, and
 * the person at the device presses the button as many times as a browser asks. main reads the daemon's file every
 * second (btnread.c) and gives it to btnrec_update, which brings the screen forward (over the PIN pad too: it shows
 * no secret, and never the numbers to press), and takes it away when the window ends or the password is set.
 * A tap on it is its Back: hidden until the phase or the last result changes. */
void btnrec_build(void);
void btnrec_update(const struct button_recovery_view *v);
void btnrec_address(const char *address);
/* The window is open (hidden by Back or not): the panel stays lit and awake. */
bool btnrec_active(void);
/* In front, or to be: ui_home returns it. */
bool btnrec_shown(void);
/* Simulator: draws a view (hidden_by_back: as if the person tapped Back). */
void btnrec_sim(const struct button_recovery_view *v, bool hidden_by_back);
/* Forgot PIN (forgot.c), the canvas board ForgotPin: the link on the PIN pad opens it, its Back is the PIN pad. */
void forgot_build(void);

/* Moonlight status and front-screen pairing PIN entry (mlpair.c). */
struct ui_ml_ops {
	bool (*submit_pin)(unsigned seq, const char *id, const char *pin);
	void (*clear_pin)(void);
};
extern struct ui_ml_ops ui_ml_ops;
void mlpair_build(void);
void mlpair_update(const struct state *st);
bool mlpair_active(void);
bool mlpair_home(void);
void mlpair_open(void);
void main_ml_chip(bool on);
void lock_ml_note(bool on);

/* The setup screens (setup.c), built and updated with the others. */
void setup_build(void);
void setup_update(const struct state *st);
/* Simulator: as if the network n was picked and password typed. */
void setup_choose(const struct wifi_net *n, const char *password);

/* Asks the system to restart (device: set by main). */
extern void (*ui_restart_cb)(void);

/* Building blocks, shared by the screens */
lv_obj_t *ui_screen(void);
/* Plain container: no style, not clickable, sized to its content. */
lv_obj_t *ui_box(lv_obj_t *parent);
void ui_register(enum screen_id id, lv_obj_t *scr);
/* Deletes every screen (before building them again). */
void ui_forget_screens(void);
void ui_pressable(lv_obj_t *obj);
lv_obj_t *ui_label(lv_obj_t *parent, const lv_font_t *font, uint32_t color, int letter_space, const char *text);
lv_obj_t *ui_tape(lv_obj_t *parent, const lv_font_t *font, const char *text);
lv_obj_t *ui_led(lv_obj_t *parent, enum led led);
void ui_led_set(lv_obj_t *led, enum led state);
/* Waiting: an amber arc turning on a dark ring (the boards' .spin), size and ring width in px. */
lv_obj_t *ui_spinner(lv_obj_t *parent, int32_t size, int32_t width);
lv_obj_t *ui_card(lv_obj_t *parent);
/* A screw head of the rack ears. */
lv_obj_t *ui_screw(lv_obj_t *parent, int size);
/* Rack ear, 14 px wide, full height, with a screw at each end; edge is the side facing the content. */
lv_obj_t *ui_ear(lv_obj_t *parent, lv_border_side_t edge);
/* Screen with the Back strip on the left; returns the content column. */
/* back_to SCR_COUNT: the caller handles the back rail (the screen's first child). */
lv_obj_t *ui_back_screen(lv_obj_t **screen, enum screen_id back_to);
void ui_go_on_click(lv_obj_t *obj, enum screen_id to);
void ui_row(lv_obj_t *obj, int gap);
void ui_column(lv_obj_t *obj, int gap);
