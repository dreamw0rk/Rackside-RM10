/* What the screens show, and the pure functions behind it (tested in test/test_unit.c). */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

/* The panel is 180x456 standing up; the app draws it lying down, turned a quarter to the left. */
#define SCREEN_W 456
#define SCREEN_H 180
#define PANEL_W 180
#define PANEL_H 456

enum lang { LANG_EN, LANG_PT, LANG_COUNT };

/* How the device reaches the network: the interface of the default route. */
enum net_kind { NET_NONE, NET_WIFI, NET_CABLE };

/* The capture driver's colorimetry word (sysfs colorimetry); bt2020 is HDR. */
enum color_word { COLOR_UNKNOWN, COLOR_BT2020, COLOR_BT709, COLOR_BT601, COLOR_SRGB };

/* Moonlight / RGB capture state, read from /run/rm10-moonlight/state/screen.json and markers. */
enum ml_mode { ML_OFF, ML_NORMAL, ML_DVBM, ML_RGB };
struct ml_pair {
	bool pending;
	unsigned seq;
	char id[40];
	char ip[48];
	double expires_at;      /* CLOCK_BOOTTIME seconds */
};
struct ml_status {
	bool running;
	bool active;
	int width, height, fps;
	int kbps, rtt_ms, gaps;
	struct ml_pair pair;
};

struct state {
	char host[64];          /* host name, as set */
	char address[48];       /* IPv4 address of the default route, "" without one */
	enum net_kind net;
	char ssid[33];          /* Wi-Fi network, when net is NET_WIFI */
	int signal_dbm;         /* Wi-Fi signal level, 0 when unknown */
	int wifi_dbm;           /* the same, read even when the cable carries the default route */
	int link_mbps;          /* cable speed, 0 when unknown */
	int temp_c;             /* processor temperature */
	bool temp_known;
	bool hdmi_signal;
	enum color_word hdmi_color;  /* the colours the computer says it sends (HDR is bt2020) */
	int hdmi_width, hdmi_height;
	int watching;           /* video clients, -1 when unknown */
	int hdmi_hz;            /* input refresh, 0 when unknown */
	bool hdmi_out_known, hdmi_out_open;  /* the HDMI output (privacy mode) */
	char os_name[32];       /* from os-release */
	char os_version[32];
	char build[16];
	char serial[32];
	char model[24];         /* hardware model, for the Device tape */
	bool video_ready;       /* kvmd answers */
	bool web_ready;         /* the web server listens */
	enum ml_mode ml_mode;
	bool ml_session;
	int ml_kbps, ml_rtt_ms;
	struct ml_pair ml_pair;
	long uptime_s;
	time_t now;             /* 0 when the clock is not set yet */
};

/* Wi-Fi setup, as the extras API reports it */
enum wifi_sec { SEC_OPEN, SEC_PSK, SEC_SAE, SEC_OTHER };

struct wifi_net {
	char ssid[33];
	int signal;             /* percent */
	enum wifi_sec sec;
	bool saved;
	int saved_id;           /* wpa_supplicant's id, when saved */
	bool current;           /* the device is on it */
};

#define WIFI_MAX 20

enum job_state { JOB_IDLE, JOB_RUNNING, JOB_DONE, JOB_FAILED };

/* A time zone of the system's table, with its offset from UTC now. */
#define TZ_MAX 512
struct tz_zone {
	char name[48];          /* "America/Sao_Paulo", "UTC" */
	int offset;             /* minutes */
};

/* Software updates, as the extras report them to the screen (update.py, screen routes). */
struct update_view {
	bool known;             /* the extras answered */
	bool checking;          /* a check is running */
	bool check_failed;      /* the last check did not reach the releases */
	bool needs_token;       /* the releases are private and no token is saved */
	time_t checked_at;      /* 0: never */
	char current[32];       /* this system's version */
	char trial_failed[64];  /* the service that kept the last new version from starting (os-health), "" when none */
	char available[32];     /* a newer release's version, "" when none */
	bool avail_signed, avail_image;
	long avail_size;        /* bytes */
	char job[16];           /* idle, downloading, verifying, ready, approving, installing, installed, restarting, error */
	int pct;
	bool job_signed, job_release;  /* job_release: the image is the release's, not a file sent on the web */
	char job_version[32];
	char job_id[17];        /* approving: the id of the request this screen made itself, else "" */
	char job_sha[65];       /* that request's image: its sha256 (hex) and size, as the extras staged it */
	long long job_size;
	bool asked;             /* an action was sent and its answer has not come yet */
};

/* What the Software update screen shows (canvas board Update, lever State). */
enum update_status {
	UPS_UNKNOWN, UPS_CURRENT, UPS_CHECKING, UPS_AVAILABLE, UPS_NO_IMAGE, UPS_DOWNLOADING, UPS_VERIFYING,
	UPS_UNSIGNED, UPS_INSTALLED, UPS_RESTARTING, UPS_CHECK_FAILED, UPS_TOKEN, UPS_FAILED
};
enum update_status update_status(const struct update_view *u);
/* A newer release is known: the amber marks on Menu and Device. */
bool update_pending(const struct update_view *u);
/* A check or an update step is running: the screen reads the state every second, so the bar moves. */
bool update_busy(const struct update_view *u);

/* A request from the web for a change that gives root: adding an SSH key, or installing an image that is not
 * verified. The root helper `approval` writes it to /run/rm10-approval/request.json, with the code the person
 * must type on the web page (never shown anywhere but the screen). */
enum web_kind { WEB_NONE, WEB_SSH_KEY, WEB_INSTALL };
struct web_request {
	enum web_kind kind;
	char id[17];            /* 16 hex digits, not secret */
	char code[7];           /* 6 digits */
	char fingerprint[52];   /* ssh key: "SHA256:" and 43 base64 characters */
	char comment[65];       /* ssh key: the key's own comment, may be empty */
	char sha256[65];        /* install: 64 hex digits */
	long long size;         /* install: bytes */
	double expires_at;      /* CLOCK_BOOTTIME seconds */
};
/* The fields as read from the file; a string is NULL when the field is missing or is not a string. */
struct web_fields {
	const char *kind, *id, *code, *fingerprint, *comment, *sha256;
	bool has_size, has_expires;
	long long size;
	double expires_at;
};

struct wifi_view {
	bool scanning, scanned, scan_failed;
	int count;
	struct wifi_net nets[WIFI_MAX];
	char first_saved[33];   /* the saved network tried first, "" with none */
	bool cable_carrier;
	/* Per interface, for the Network screen: first IPv4 address, "" without one. */
	char cable_ip[48], wifi_ip[48];
	bool cable_static;      /* the cable has a fixed address, set on the web page */
	char wifi_ssid[33];     /* the network the Wi-Fi is on, "" when not on one */
	/* The serial console on USB, as the extras report it. */
	struct {
		bool known, on, forced, root_password, busy, failed;
	} serial;
	/* Virtual media (drives in the USB gadget), on unless turned off here. */
	struct {
		bool known, on, busy, failed;
	} media;
	/* SSH over the network: on, forced on (development image), whether a key exists (added on the web). */
	struct {
		bool known, on, forced, has_keys, busy, failed;
	} ssh;
	/* The time zone in use; zones_seq changes when the list of zones arrives. */
	bool tz_known, tz_busy;
	char tz_zone[48];
	int tz_offset;
	unsigned zones_seq;
	/* The first web password's code, while the setup page waits for it ("" otherwise). */
	char setup_code[8];
	int setup_left;         /* seconds */
	enum job_state job;
	char job_ssid[33];
	char job_error[96];
	/* The setup by phone: the device's own Wi-Fi. busy while it starts or stops; failed when it could not. */
	struct {
		bool on, busy, failed;
		bool clash;  /* failed because the network around uses 10.42.0.x, which the own Wi-Fi needs */
		char ssid[33], password[64], page[32];
		int phones, left;
	} phone;
	struct update_view update;
	/* The web request waiting for its code, kind WEB_NONE without one (read from the file, not the extras). */
	struct web_request web;
};

/* Touch point (panel axes, 0..max) to screen point. */
void touch_to_screen(int tx, int ty, int max_x, int max_y, int *x, int *y);
/* Byte offset in the panel framebuffer of screen point x, y. */
size_t screen_to_fb(int x, int y, size_t stride);

/* "MON 07 DEC", "SEG 07 DEZ" */
void format_date(char *buf, size_t len, const struct tm *tm, enum lang lang);
/* "17:39" */
void format_time(char *buf, size_t len, const struct tm *tm);
/* "3 days 4 h", "1 day 0 h", "5 h 12 min", "12 min"; "3 dias 4 h" in Portuguese */
void format_uptime(char *buf, size_t len, long seconds, enum lang lang);
/* "3 d 4 h", "5 h 12 min", "12 min": the same in both languages */
void format_uptime_short(char *buf, size_t len, long seconds);
/* The standard Wi-Fi join QR code's text, "WIFI:T:WPA;S:<name>;P:<password>;;", with the characters the
 * format reserves escaped. Cut short (never overflowing) when len is too small. */
void wifi_qr_text(char *buf, size_t len, const char *ssid, const char *password);
/* Copy in capitals. */
void upper_copy(char *dst, size_t len, const char *src);
/* "HDMI 1920×1080", or "NO SIGNAL" / "SEM SINAL" */
void format_hdmi(char *buf, size_t len, const struct state *st, enum lang lang);
/* "1 Gb/s", "100 Mb/s", "2.5 Gb/s"; "" when unknown */
void format_link(char *buf, size_t len, int mbps);
/* Wi-Fi bars, 1 to 4, from the signal level in dBm; 0 when unknown */
int signal_bars(int dbm);
/*
 * "The screen is off": the picture arrives but is all black. One sample a second (mean and peak luma, 0 to
 * 255, from a small grid of the picture); black when the mean is under BLANK_MEAN_MAX and the peak under
 * BLANK_PEAK_MAX for BLANK_SAMPLES samples in a row, and the first sample that is not black undoes it. The
 * app's BlankDetector: video black and JPEG noise pass, a dark terminal with text or a cursor does not.
 */
#define BLANK_MEAN_MAX 20
#define BLANK_PEAK_MAX 40
#define BLANK_SAMPLES 3
struct blank {
	int run;
	bool blank;
};
bool blank_sample(struct blank *b, int mean, int peak);
/* Mean and peak luma of an XRGB8888 picture, every step-th pixel each way. */
void picture_luma(const uint32_t *px, int w, int h, int step, int *mean, int *peak);
/* "UTC", "UTC−3", "UTC+5:30" (offset in minutes) */
void format_utc_offset(char *buf, size_t len, int minutes);
/* A zone name to show: "America/Sao_Paulo" as "America/Sao Paulo"; skip leaves out that many leading
 * parts ("Sao Paulo", "Argentina/Buenos Aires"). */
void format_zone(char *buf, size_t len, const char *zone, int skip);
/* The status of an HTTP answer's first line ("HTTP/1.0 200 OK" is 200), read within len bytes: the buffer
 * is binary and has no NUL after the bytes read. -1 when it is not a status line. */
int http_status_line(const unsigned char *buf, size_t len);
/* SHA-256 of data, as 64 lowercase hex digits and a NUL. */
void sha256_hex(const void *data, size_t len, char out[65]);
/* The screen PIN: exactly PIN_LEN digits. */
#define PIN_LEN 4
bool pin_valid(const char *pin);
/* What the settings keep for a PIN: sha256 of "salt:pin", in hex. */
void pin_hash(const char *salt, const char *pin, char out[65]);

/* dBm to 0..100 percent: -100 or less is 0, -50 or more is 100. */
int signal_percent(int dbm);
/* Wi-Fi bars, 1 to 4, from the signal in percent (scan results) */
int signal_bars_percent(int percent);
/* A password the network's security accepts: 8 to 63 printable ASCII for WPA, none when open. */
bool wifi_password_ok(enum wifi_sec sec, const char *password);
/* The end of text that fits in max characters (UTF-8 aware): "…" and the last max - 1. */
void tail_copy(char *dst, size_t len, const char *text, int max);
/* Refresh in Hz, rounded, from a pixel clock and the total (visible plus blanking) frame size; 0 when unknown. */
int refresh_hz(unsigned long long pixelclock, int total_w, int total_h);
/* The word of the colorimetry file ("bt2020\n" and so on); unknown for anything else, and for NULL. */
enum color_word color_parse(const char *text);
/*
 * The HDR badge: on for bt2020, off for another known word, and kept through "unknown" (a relock, 0.5 to 1.5 s)
 * for HDR_KEEP_MS from its first reading. Call it with each reading; now in ms, wrap-safe.
 */
#define HDR_KEEP_MS 3000
struct hdr_badge {
	bool on;
	bool unknown;
	uint32_t unknown_since;
};
bool hdr_badge_update(struct hdr_badge *b, enum color_word word, uint32_t now);
/* The HDMI output with the privacy mode set (0 open, 2 closed, 3 closed while someone watches). */
bool hdmi_out_open(int mode, bool watched);
/* The largest JPEG scale 1/8, 1/4, 1/2 or 1 that still gives at least min_w x min_h. */
int jpeg_scale_denom(int w, int h, int min_w, int min_h);
/* Fits a src_w x src_h picture inside dst_w x dst_h, keeping its shape, centred. */
void fit_inside(int src_w, int src_h, int dst_w, int dst_h, int *x, int *y, int *w, int *h);

/* WebSocket frames, as much as a client that only keeps the connection needs. */
enum { WS_TEXT = 1, WS_BINARY = 2, WS_CLOSE = 8, WS_PING = 9, WS_PONG = 10 };
#define WS_BAD ((size_t)-1)
/*
 * A frame from the server at the start of buf: its total size, 0 when not all of it arrived yet, WS_BAD
 * when it cannot be read (masked, or too big for this client).
 */
size_t ws_frame_parse(const unsigned char *buf, size_t len, int *opcode, size_t *payload_off, size_t *payload_len);
/* A final client frame (masked, payload up to 125 bytes) into out, which needs len + 6 bytes; its size. */
size_t ws_frame_make(unsigned char *out, int opcode, const unsigned char *payload, size_t len, const unsigned char mask[4]);

/* One line of the credits list: main<TAB>name<TAB>version<TAB>license. Edits line in place. */
struct credit {
	bool main;
	const char *name, *version, *license;
};
bool credit_parse(char *line, struct credit *out);

/* The Access screen's virtual media row: the line under its name, in the order that matters (a row still
 * being read or changed says so; a failed change says so before anything else is offered). */
enum media_line { MEDIA_LINE_UNKNOWN, MEDIA_LINE_CHANGING, MEDIA_LINE_FAILED, MEDIA_LINE_NO_PIN, MEDIA_LINE_ON,
		  MEDIA_LINE_OFF };
enum media_line media_line(bool known, bool busy, bool failed, bool on, bool pin);
/* The row's switch changes only once it is read, while idle, and with a PIN. */
bool media_can_change(bool known, bool busy, bool pin);
/* Whether virtual media is on: what the USB gadget really has (1 drive, 0 none) wins over the saved switch
 * when they disagree; -1 is "no gadget to ask", and the saved switch stands. */
bool media_is_on(bool saved_on, int gadget);
/* A failed change stays on the row until the state read matches what was asked for (or the next tap). */
bool media_failed_after_poll(bool failed, bool known, bool on, bool asked_on);

/* "en", "pt" */
const char *lang_code(enum lang lang);
/* Language from its code; false when unknown. */
bool lang_parse(const char *code, enum lang *lang);
/* A clock before 2025 was not set by the network yet. */
bool clock_is_set(time_t now);

/* Checks every field strictly (the file is written by root, but the screen trusts nothing it reads): false,
 * and out untouched, when anything is wrong. */
bool web_request_parse(const struct web_fields *f, struct web_request *out);
/* Seconds since boot, the clock the helper counts the request's lifetime in (CLOCK_BOOTTIME). */
double boot_seconds(void);
/* Whole seconds left, rounded up; 0 once it expired. */
int web_left(const struct web_request *r, double now);
/* "5 min" from 5 minutes down to the last one, then "45 s" */
void format_left(char *buf, size_t len, int seconds);
/* "527 064" from "527064" */
void format_code(char *buf, size_t len, const char *code);
/* What the person is asked to approve, as two short lines under the title. Line 1: the key's fingerprint cut in
 * the middle, or "sha256 " and the image's first 16 hex digits. Line 2: the key's own comment in quotes ("" when
 * there is none), or the image's size ("54.7 MB", no quotes). */
void web_subject(char *buf, size_t len, const struct web_request *r);
void web_comment(char *buf, size_t len, const struct web_request *r);
/* A request this screen made itself (the screen's own install) is not "a web request": its id is set here
 * by that flow, and the web screen skips it. "" clears. */
void web_own_id_set(const char *id);
bool web_is_own(const char *id);
/* Between the screen's install being asked for and root's answer (its id) there is a moment in which the request
 * exists and its id is not known: install requests are not shown until `until` (boot seconds), or until this
 * is called with 0 (the id arrived, or the install failed). */
void web_own_expect(double until);
/* The screen reads the code of its own install, and only then: a hold on Install (armed_at, boot seconds) asks for
 * one request, made after the hold (its life began at expires_at - WEB_LIFETIME), for the image the job says (sha256
 * and size, both known), within WEB_ARM_MAX_S of the hold. Anything else is not the screen's own. */
#define WEB_LIFETIME 300
#define WEB_ARM_MAX_S 600
bool web_own_accept(const struct web_request *r, double armed_at, double now, const char *sha256, long long size);
/* The hold on Install of an image that is not signed, as netsetup.c keeps it: one request, read at most
 * WEB_ARM_MAX_S after the hold (a download and the copy of a big image take minutes). What binds it to the hold
 * is web_own_accept: made after the hold, for the image the job names. */
struct own_arm {
	bool armed;
	double at;              /* boot seconds: the hold */
};
void own_arm_hold(struct own_arm *a, double now);
void own_arm_disarm(struct own_arm *a);
bool own_arm_ok(const struct own_arm *a, double now);
/* How much the web may ask of the screen. After Later or Refuse a new request neither comes forward nor lights
 * the panel for WEB_BACKOFF_MIN, which doubles at each dismissal up to WEB_BACKOFF_MAX; a used code or a tap on
 * the chip start over. Whatever the backoff, at most WEB_PULLS_PER_HOUR pull-forwards and WEB_LIT_PER_HOUR
 * seconds lit per hour (boot seconds; the lit hour starts at its first lit second). */
#define WEB_BACKOFF_MIN 600
#define WEB_BACKOFF_MAX 3600
#define WEB_PULLS_PER_HOUR 4
#define WEB_LIT_PER_HOUR 300
struct web_pace {
	double quiet_until, backoff;
	double pulls[WEB_PULLS_PER_HOUR];
	int n_pulls;
	double lit_from, lit_used;
};
void web_pace_dismiss(struct web_pace *p, double now);
void web_pace_reset(struct web_pace *p);   /* the backoff only: the hourly caps stay */
bool web_pace_pull_ok(const struct web_pace *p, double now);
void web_pace_pulled(struct web_pace *p, double now);
bool web_pace_lit_ok(const struct web_pace *p, double now);
void web_pace_lit(struct web_pace *p, double now, double seconds);
/* The small amber "web request" chip on the home screen: a request that is live and readable but is not in front. */
bool web_chip_visible(const struct web_request *r, double now, bool locked, const char *refused_id);
/* The first WEB_AWAKE_S seconds a request is known keep the panel lit; after that it sleeps as usual. */
#define WEB_AWAKE_S 120
bool web_keeps_awake(double first_seen, double now);
/* The front screen shows "Erasing" once the reset button has been held 10 s, and the device restarts by itself.
 * If it has not restarted after RESET_GIVE_UP_MS, the reset is stuck (the erase or the restart failed): the
 * screen stops saying it is erasing and tells the person to power-cycle the device. */
#define RESET_GIVE_UP_MS 60000
bool reset_gave_up(uint32_t erasing_ms);
/* The Web access screen: hold to reset web access, then follow root's status file (rm10-web-reset.service writes
 * /run/rm10/web-reset.json: result running, ok or failed, and "at", whole seconds since boot). */
#define WEB_RESET_HOLD_MS 2000
/* The unit gives up after 5 minutes (TimeoutStartSec) and a margin more: after that the screen says failed. */
#define WEB_RESET_GIVE_UP_S 330
/* A hold while a run is already going (root started it over SSH, say) joins that job: systemd writes no new running
 * record. Only when a running record of an older run was read after the hold (that is what a run already active looks
 * like, the file being polled every second), and after this many seconds without a record of its own, an end that came
 * after the hold is taken as the result. Without that, the screen waits for its own record or gives up. */
#define WEB_RESET_JOIN_S 5
enum web_reset_result { WRR_NONE, WRR_RUNNING, WRR_OK, WRR_FAILED };
/* The three ends that are not Done, by what the run left behind: UNCHANGED (nothing was touched), PARTIAL (some of
 * the web access may remain) and FAILED (the web did not come back). */
enum web_reset_state { WR_IDLE, WR_HOLDING, WR_WORKING, WR_DONE, WR_UNCHANGED, WR_PARTIAL, WR_FAILED };
/* What the screen reads: root's status file (WRR_NONE: no file, or not valid) and whether the web has no password
 * (the flag /run/rm10/web-setup exists). */
struct web_reset_view {
	enum web_reset_result result;
	double started;         /* boot second of the run's own running record, the same in every record of the run */
	double at;
	char step[24];          /* the last step on ok, the first that failed on failed (web-reset's status file) */
	bool no_password;
};
struct web_reset {
	enum web_reset_state state;
	double started_at;      /* boot seconds, read just before the start was asked */
	double ended_at;        /* boot seconds, when the state became a result */
	bool saw_own;           /* a record of this run's own was seen */
	bool saw_foreign;       /* a running record of an older run was read after the hold: a run was already going */
};
enum web_reset_result web_reset_result_of(const char *text);
/* The end a failed run is, from the step web-reset names: the first step that failed, except that a step that leaves the
 * web down (start-sockets, restart-extras, start-web) wins over an earlier one. stop-web and totp stop before any file
 * changes, and approval runs before the key (UNCHANGED for stop-web and totp; approval is PARTIAL, as its failure leaves
 * an approval behind while the run goes on); passwords, flag, restart-kvmd and restart-others run after the key is gone
 * and leave part of it (PARTIAL); os-commit is last and the web is back, so the reset is DONE; start-sockets,
 * restart-extras, start-web, killed and any step not known are FAILED. */
enum web_reset_state web_reset_end_of(const char *step);
/* The status file's text, exactly as web-reset writes it ({"result":"..","step":"..","started":N,"at":N} and a newline):
 * false, and out left with result WRR_NONE, for anything else (cut short, a sign or a fraction in a number, an unknown
 * result, a missing or extra field). out->no_password is not touched. */
bool web_reset_parse(const char *text, struct web_reset_view *out);
/* A result stays in front this long before the screen may go home or to sleep. */
#define WEB_RESET_RESULT_S 30
/* The screen must not go home or to sleep: a hold, the reset running, or a result (of any kind) that is not yet
 * WEB_RESET_RESULT_S old. */
bool web_reset_busy(const struct web_reset *w, double now);
/* 0..100: how much of the hold is done. */
int web_reset_hold_pct(uint32_t held_ms);
bool web_reset_hold_done(uint32_t held_ms);
void web_reset_press(struct web_reset *w);
void web_reset_release(struct web_reset *w);
/* The start was asked at boot second now (read before the command ran): launched false (the command failed) is UNCHANGED at once. */
void web_reset_launch(struct web_reset *w, double now, bool launched);
/* Once a second while working, at boot second now. A record whose "started" is before the second of the start (a run
 * before this one) says nothing. */
void web_reset_poll(struct web_reset *w, const struct web_reset_view *v, double now);
/* OK on Done or Failed: back to idle. */
void web_reset_ack(struct web_reset *w);
/* Button recovery: an owner with no way in presses the reset button 3 times, quickly. The root daemon runs the web
 * reset and opens a 10 minute window, and writes its view to /run/rm10/button-recovery.json (root, 0644, atomically;
 * docs/dev/system.md, "Button recovery"). The screen reads it, says what the person at the device is to do, and
 * NEVER shows the numbers to press: they belong to one browser, and showing them here would let whoever asked
 * first, even a stranger on the network, have the owner press for them. */
enum br_phase { BRP_NONE, BRP_RESETTING, BRP_OPEN, BRP_CLOSED };
enum br_last { BRL_NULL, BRL_SECOND, BRL_CONFIRMED, BRL_REFUSED, BRL_NONE_RESULT };
enum br_reason { BRR_NONE, BRR_TWO, BRR_COUNT, BRR_EXPIRED };
struct button_recovery_view {
	enum br_phase phase;        /* BRP_NONE: no file, or not valid */
	double until;               /* boot seconds the window ends: only while open (has_until) */
	bool has_until;
	double resetting_since;     /* boot second the screen first saw resetting (set by the screen, not read) */
	int presses;                /* the burst in progress, 0 when none */
	int asking;                 /* active claims */
	bool confirmed;
	enum br_last last;          /* the daemon's last result (BRL_NULL: null) */
	enum br_reason reason;      /* of a refusal */
	double last_at;             /* boot seconds */
};
enum br_state { BR_HIDDEN, BR_RESETTING, BR_OPEN, BR_ASKING, BR_PRESSING, BR_TWO, BR_COUNT, BR_CONFIRMED };
/* The file's text, as the daemon writes it (JSON, one object, the keys in any order):
 * {"phase":"closed|resetting|open","until":null|N,"presses":N,"asking":N,"confirmed":false,"last":null|
 * {"result":"second|confirmed|refused|none","reason":"two|count|expired|","at":N}}
 * until is a number while open and null otherwise; asking and confirmed are 0 and false unless open; the reason may
 * be missing, null or "" (no reason). Numbers are whole and not negative, presses and asking at most 9999. False,
 * and out left with phase BRP_NONE, for anything else (cut short, an unknown word or key, a repeated key, a wrong
 * type, a missing field, text after the object). */
bool button_recovery_parse(const char *text, struct button_recovery_view *out);
/* The reset takes about 20 s: a resetting phase the screen has seen for longer than this is a daemon that died, and
 * is not shown (and does not keep the panel awake). */
#define BR_RESETTING_GIVE_UP_S 360
/* The reset button held this long (ms) or more is the factory reset's countdown; a press shorter than that is
 * one the recovery counts, and leaves the counters in front while the window is open. */
#define BR_PRESS_MAX_MS 1000
/* Whether the factory reset's countdown shows for a button held held_ms (0: not held). While the recovery window is
 * open a press under BR_PRESS_MAX_MS is one the recovery counts, and the counters stay in front. */
bool reset_held_shown(uint32_t held_ms, bool recovery_open);
/* The boot second resetting is counted from, given the one before (0: none): 0 outside resetting, now when it
 * starts or when a new gesture cleared last (prev is the view before cur), else unchanged. */
double button_recovery_resetting_since(double since, const struct button_recovery_view *prev,
				       const struct button_recovery_view *cur, double now);
/* A refusal is said for this long, then the screen says what is there now. */
#define BR_REFUSAL_S 20
/* What the screen says at boot second now. BR_HIDDEN: no window (closed, no file, or an open one whose end has passed). */
enum br_state button_recovery_state(const struct button_recovery_view *v, double now);
/* Whole seconds left of an open window, rounded up, 0 once it ended or with no end known (resetting), never more
 * than the 10 minutes. */
#define BR_WINDOW_S 600
int button_recovery_left(const struct button_recovery_view *v, double now);
/* Same phase, same last result, and no claim (asking) or press count that came up from 0 since: a Back hides the
 * screen until this is false. a is the view when Back was tapped, b the one now. */
bool button_recovery_same_event(const struct button_recovery_view *a, const struct button_recovery_view *b);
/* factory-reset could not erase a credential and says so in a file: each start shows it for this long. */
#define RESET_INCOMPLETE_MS 30000
bool reset_incomplete_due(bool marker, uint32_t since_start_ms);
/* "Later" hides the code of that id, not the note on the lock screen, and does not end the request. */
enum web_view web_view_hide(enum web_view v, const struct web_request *r, const char *later_id);
/* What a request asks of the screen:
 * WEB_VIEW_CODE shows the code; WEB_VIEW_NOTE: one line on the PIN pad (locked, the code stays hidden);
 * WEB_VIEW_WAIT: it would show, but a PIN or a Wi-Fi password is being typed; NONE: nothing (no request,
 * expired, the screen's own, or refused here). */
enum web_view { WEB_VIEW_NONE, WEB_VIEW_CODE, WEB_VIEW_NOTE, WEB_VIEW_WAIT };
enum web_view web_view_of(const struct web_request *r, double now, bool locked, bool entering, const char *refused_id);

/* Moonlight status and front-screen pairing PIN helpers (tested in test/test_unit.c). */
#define ML_PAIR_TIMEOUT_S 45
bool ml_status_parse(const char *text, struct ml_status *out);
void format_moonlight(char *buf, size_t len, const struct state *st, enum lang lang);
int ml_pair_left(const struct ml_pair *p, double now);
enum ml_pair_view { MLP_NONE, MLP_PROMPT, MLP_NOTE, MLP_WAIT };
enum ml_pair_view ml_pair_view_of(const struct ml_pair *p, double now, bool locked, bool entering, unsigned dismissed_seq);
bool ml_pin_format(char *buf, size_t len, unsigned seq, const char *id, const char *pin);
bool ml_capture_busy(bool ml_session, enum ml_mode mode);
