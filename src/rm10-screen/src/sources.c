#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "sources.h"

#include <arpa/inet.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <jansson.h>
#include <linux/v4l2-subdev.h>
#include <net/if.h>
#include <pthread.h>
/* After net/if.h: its linux/if.h then skips what net/if.h already declared. */
#include <linux/wireless.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>

#include "http.h"

#define KVMD_SOCK "/run/kvmd/kvmd.sock"
#define STREAMER_SOCK "/run/kvmd/ustreamer.sock"
#define COLORIMETRY_FILE "/sys/bus/i2c/devices/1-002b/colorimetry"  /* the capture driver's word; no I2C to read */
#define PRIVACY_FILE "/userdata/system/kvmd/privacy"
#define ML_STATUS_FILE "/run/rm10-moonlight/state/screen.json"
#define ML_LEASE_FILE "/run/rm10-moonlight/state/hdmi.lease"
#define ML_EARLY_FILE "/run/rm10-moonlight/early"
#define ML_RGB_MARKER "/run/systemd/system/rm10-isp.service.d/95-rgb.conf"

static void read_line(const char *path, char *buf, size_t len)
{
	FILE *f = fopen(path, "r");

	buf[0] = '\0';
	if (!f)
		return;
	if (fgets(buf, (int)len, f))
		buf[strcspn(buf, "\r\n")] = '\0';
	fclose(f);
}

/* KEY=value or KEY="value" from os-release */
static void os_release(const char *key, char *buf, size_t len)
{
	FILE *f = fopen("/etc/os-release", "r");
	char line[256];
	size_t klen = strlen(key);

	buf[0] = '\0';
	if (!f)
		return;
	while (fgets(line, sizeof(line), f)) {
		char *v;

		if (strncmp(line, key, klen) || line[klen] != '=')
			continue;
		v = line + klen + 1;
		v[strcspn(v, "\r\n")] = '\0';
		if (*v == '"') {
			v++;
			v[strcspn(v, "\"")] = '\0';
		}
		snprintf(buf, len, "%s", v);
		break;
	}
	fclose(f);
}

void sources_init(struct state *st)
{
	char raw[64];

	os_release("NAME", st->os_name, sizeof(st->os_name));
	os_release("VERSION_ID", st->os_version, sizeof(st->os_version));
	os_release("BUILD_ID", st->build, sizeof(st->build));
	read_line("/proc/device-tree/serial-number", raw, sizeof(raw));
	upper_copy(st->serial, sizeof(st->serial), raw);
	st->watching = -1;
}

/* Interface of the default route with the lowest metric, from /proc/net/route. */
static bool default_iface(char *name, size_t len)
{
	FILE *f = fopen("/proc/net/route", "r");
	char line[256], iface[IF_NAMESIZE];
	unsigned long dest, flags;
	int metric, best = -1;

	if (!f)
		return false;
	while (fgets(line, sizeof(line), f)) {
		if (sscanf(line, "%15s %lx %*x %lx %*d %*d %d", iface, &dest, &flags, &metric) != 4)
			continue;
		if (dest != 0 || !(flags & 1 /* RTF_UP */))
			continue;
		if (best < 0 || metric < best) {
			best = metric;
			snprintf(name, len, "%s", iface);
		}
	}
	fclose(f);
	return best >= 0;
}

static void read_address(struct state *st, const char *iface)
{
	struct ifaddrs *list, *ifa;

	st->address[0] = '\0';
	if (getifaddrs(&list))
		return;
	for (ifa = list; ifa; ifa = ifa->ifa_next) {
		if (!ifa->ifa_addr || ifa->ifa_addr->sa_family != AF_INET || strcmp(ifa->ifa_name, iface))
			continue;
		inet_ntop(AF_INET, &((struct sockaddr_in *)ifa->ifa_addr)->sin_addr, st->address,
			  sizeof(st->address));
		break;
	}
	freeifaddrs(list);
}

/* Network name of a Wi-Fi interface, from the wireless extensions (no privileges needed). */
static void read_ssid(struct state *st, const char *iface)
{
	struct iwreq req = { 0 };
	int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);

	st->ssid[0] = '\0';
	if (fd < 0)
		return;
	snprintf(req.ifr_name, sizeof(req.ifr_name), "%s", iface);
	req.u.essid.pointer = st->ssid;
	req.u.essid.length = sizeof(st->ssid) - 1;
	if (!ioctl(fd, SIOCGIWESSID, &req))
		st->ssid[req.u.essid.length < sizeof(st->ssid) ? req.u.essid.length : sizeof(st->ssid) - 1] = '\0';
	else
		st->ssid[0] = '\0';
	close(fd);
}

/* Signal level in dBm, from /proc/net/wireless: "wlan0: 0000   70.  -27.  -256 ..." */
static void read_signal(struct state *st, const char *iface)
{
	FILE *f = fopen("/proc/net/wireless", "r");
	char line[256], name[IF_NAMESIZE + 1];
	float level;

	st->signal_dbm = 0;
	if (!f)
		return;
	while (fgets(line, sizeof(line), f)) {
		if (sscanf(line, " %16[^:]: %*x %*f %f", name, &level) == 2 && !strcmp(name, iface)) {
			st->signal_dbm = (int)level;
			break;
		}
	}
	fclose(f);
}

/* The Wi-Fi signal whatever carries the default route: the first interface /proc/net/wireless lists. */
static void read_wifi_signal(struct state *st)
{
	FILE *f = fopen("/proc/net/wireless", "r");
	char line[256], name[IF_NAMESIZE + 1];
	float level;

	st->wifi_dbm = 0;
	if (!f)
		return;
	while (fgets(line, sizeof(line), f))
		if (sscanf(line, " %16[^:]: %*x %*f %f", name, &level) == 2) {
			st->wifi_dbm = (int)level;
			break;
		}
	fclose(f);
}

static void read_network(struct state *st)
{
	char iface[IF_NAMESIZE], path[300], buf[32];

	read_wifi_signal(st);
	st->net = NET_NONE;
	st->ssid[0] = '\0';
	st->signal_dbm = 0;
	st->link_mbps = 0;
	if (!default_iface(iface, sizeof(iface))) {
		st->address[0] = '\0';
		return;
	}
	read_address(st, iface);
	if (!st->address[0])
		return;
	snprintf(path, sizeof(path), "/sys/class/net/%s/wireless", iface);
	if (!access(path, F_OK)) {
		st->net = NET_WIFI;
		read_ssid(st, iface);
		read_signal(st, iface);
	} else {
		st->net = NET_CABLE;
		snprintf(path, sizeof(path), "/sys/class/net/%s/speed", iface);
		read_line(path, buf, sizeof(buf));
		st->link_mbps = atoi(buf);
	}
}

/* The processor's temperature zone (cpu-thermal), or the first one. */
static void read_temp(struct state *st)
{
	static char path[300];
	char buf[32];

	if (!path[0]) {
		int i;

		snprintf(path, sizeof(path), "/sys/class/thermal/thermal_zone0/temp");
		for (i = 0; i < 8; i++) {
			char type_path[300];

			snprintf(type_path, sizeof(type_path), "/sys/class/thermal/thermal_zone%d/type", i);
			read_line(type_path, buf, sizeof(buf));
			if (!strcmp(buf, "cpu-thermal")) {
				snprintf(path, sizeof(path), "/sys/class/thermal/thermal_zone%d/temp", i);
				break;
			}
		}
	}
	read_line(path, buf, sizeof(buf));
	st->temp_known = buf[0] != '\0';
	st->temp_c = (atoi(buf) + 500) / 1000;
}

static void read_moonlight(struct state *st)
{
	char text[1024];
	struct ml_status s;
	ssize_t n;
	int fd;
	bool has_lease, is_rgb, is_dvbm, parsed = false;

	memset(&s, 0, sizeof(s));
	fd = open(ML_STATUS_FILE, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
	if (fd >= 0) {
		n = read(fd, text, sizeof(text) - 1);
		close(fd);
		if (n > 0 && n < (ssize_t)sizeof(text) - 1) {
			text[n] = '\0';
			parsed = ml_status_parse(text, &s);
		}
	}
	has_lease = access(ML_LEASE_FILE, F_OK) == 0;
	is_rgb = access(ML_RGB_MARKER, F_OK) == 0;
	is_dvbm = access(ML_EARLY_FILE, F_OK) == 0;
	if (is_rgb)
		st->ml_mode = ML_RGB;
	else if (is_dvbm)
		st->ml_mode = ML_DVBM;
	else if (parsed && s.running)
		st->ml_mode = ML_NORMAL;
	else
		st->ml_mode = ML_OFF;
	st->ml_session = (parsed && s.active) || has_lease || is_rgb;
	st->ml_kbps = (parsed && s.active) ? s.kbps : 0;
	st->ml_rtt_ms = (parsed && s.active) ? s.rtt_ms : 0;
	st->ml_pair = parsed ? s.pair : (struct ml_pair){ 0 };
}

void sources_poll_fast(struct state *st)
{
	char buf[64];

	/* The time zone can change (Display > Time zone, the web page): tzset rereads /etc/localtime, which
	 * localtime_r alone does not. */
	tzset();
	st->now = time(NULL);
	read_line("/proc/uptime", buf, sizeof(buf));
	st->uptime_s = strtol(buf, NULL, 10);
	if (gethostname(st->host, sizeof(st->host)))
		st->host[0] = '\0';
	st->host[sizeof(st->host) - 1] = '\0';
	read_network(st);
	read_temp(st);
	read_line(COLORIMETRY_FILE, buf, sizeof(buf));  /* No file (an older kernel): unknown, no badge */
	st->hdmi_color = color_parse(buf);
	read_moonlight(st);
}

/* The HDMI capture chip's subdevice, found by name (its number depends on probe order). */
static int open_capture(void)
{
	static char path[300];
	DIR *dir;
	struct dirent *e;

	if (!path[0]) {
		dir = opendir("/sys/class/video4linux");
		if (!dir)
			return -1;
		while ((e = readdir(dir))) {
			char name_path[300], name[64];

			if (strncmp(e->d_name, "v4l-subdev", 10))
				continue;
			snprintf(name_path, sizeof(name_path), "/sys/class/video4linux/%s/name", e->d_name);
			read_line(name_path, name, sizeof(name));
			if (strcasestr(name, "lt6911")) {
				snprintf(path, sizeof(path), "/dev/%s", e->d_name);
				break;
			}
		}
		closedir(dir);
		if (!path[0])
			return -1;
	}
	{
		int fd = open(path, O_RDWR | O_CLOEXEC);

		if (fd < 0 && (errno == ENOENT || errno == ENODEV))
			path[0] = '\0';
		return fd;
	}
}

/* The chip reports the input's timings even while nobody is watching. */
static void read_hdmi(struct state *st)
{
	struct v4l2_dv_timings t = { 0 };
	int fd = open_capture();

	st->hdmi_signal = false;
	if (fd < 0)
		return;
	if (!ioctl(fd, VIDIOC_SUBDEV_QUERY_DV_TIMINGS, &t) && t.type == V4L2_DV_BT_656_1120 && t.bt.width) {
		st->hdmi_signal = true;
		st->hdmi_width = (int)t.bt.width;
		st->hdmi_height = (int)t.bt.height;
		st->hdmi_hz = refresh_hz(t.bt.pixelclock, (int)V4L2_DV_BT_FRAME_WIDTH(&t.bt),
					 (int)V4L2_DV_BT_FRAME_HEIGHT(&t.bt));
	}
	close(fd);
}

/* Someone has the video: kvmd runs the streamer, listening on its socket (the extras' check). */
static bool streamer_running(void)
{
	char line[512];
	bool found = false;
	FILE *f = fopen("/proc/net/unix", "re");

	if (!f)
		return false;
	while (!found && fgets(line, sizeof(line), f)) {
		size_t n = strcspn(line, "\n");

		line[n] = '\0';
		found = n >= sizeof(STREAMER_SOCK) && !strcmp(line + n - (sizeof(STREAMER_SOCK) - 1), STREAMER_SOCK) &&
			line[n - sizeof(STREAMER_SOCK)] == ' ';
	}
	fclose(f);
	return found || access(ML_LEASE_FILE, F_OK) == 0 || access(ML_RGB_MARKER, F_OK) == 0;
}

/* The HDMI output follows the privacy mode the web page sets. */
static void read_hdmi_out(struct state *st)
{
	FILE *f = fopen(PRIVACY_FILE, "re");
	int mode = 0;

	if (f) {
		if (fscanf(f, "%d", &mode) != 1 || (mode != 0 && mode != 2 && mode != 3))
			mode = 0;
		fclose(f);
	}
	st->hdmi_out_known = true;
	st->hdmi_out_open = hdmi_out_open(mode, streamer_running());
}

/* What the kvmd thread last read. The UI thread only copies it, under the lock. */
static struct {
	bool started, video_ready;
	int watching;
	char model[24];
} kvmd = { .watching = -1 };
static pthread_mutex_t kvmd_lock = PTHREAD_MUTEX_INITIALIZER;

/*
 * Viewers, from kvmd's streamer state: MJPEG clients, plus one when the H.264 sink (WebRTC through
 * Janus) has any. kvmd does not count WebRTC viewers one by one.
 */
static void read_kvmd(void)
{
	static char body[65536];
	json_t *root, *streamer, *v;
	bool have_model;
	int watching = 0, status = http_unix(KVMD_SOCK, "GET", "/streamer", NULL, body, sizeof(body));

	pthread_mutex_lock(&kvmd_lock);
	kvmd.video_ready = status == 200;
	if (status != 200)
		kvmd.watching = -1;
	have_model = kvmd.model[0];
	pthread_mutex_unlock(&kvmd_lock);
	if (status != 200)
		return;
	root = json_loads(body, 0, NULL);
	streamer = json_object_get(json_object_get(root, "result"), "streamer");
	if (json_is_object(streamer)) {
		v = json_object_get(json_object_get(streamer, "stream"), "clients");
		if (json_is_integer(v))
			watching = (int)json_integer_value(v);
		v = json_object_get(json_object_get(json_object_get(streamer, "sinks"), "h264"), "has_clients");
		if (json_is_true(v))
			watching++;
	}
	json_decref(root);
	pthread_mutex_lock(&kvmd_lock);
	kvmd.watching = watching;
	pthread_mutex_unlock(&kvmd_lock);

	if (!have_model && http_unix(KVMD_SOCK, "GET", "/info?fields=system", NULL, body, sizeof(body)) == 200) {
		root = json_loads(body, 0, NULL);
		v = json_object_get(json_object_get(json_object_get(json_object_get(root, "result"), "system"),
						    "platform"), "model");
		if (json_is_string(v)) {
			pthread_mutex_lock(&kvmd_lock);
			snprintf(kvmd.model, sizeof(kvmd.model), "%s", json_string_value(v));
			pthread_mutex_unlock(&kvmd_lock);
		}
		json_decref(root);
	}
}

/* kvmd can answer slowly and its calls block, so they run here and never on the UI thread. */
static void *kvmd_worker(void *arg)
{
	for (;;) {
		read_kvmd();
		sleep(3);
	}
	return NULL;
}

/* Starts the kvmd thread once, and takes what it has read so far. */
static void take_kvmd(struct state *st)
{
	pthread_t t;

	if (!kvmd.started) {
		kvmd.started = true;
		if (pthread_create(&t, NULL, kvmd_worker, NULL) == 0)
			pthread_detach(t);
		else
			fprintf(stderr, "kvmd thread failed\n");
	}
	pthread_mutex_lock(&kvmd_lock);
	st->video_ready = kvmd.video_ready;
	st->watching = st->ml_session ? (kvmd.watching >= 0 ? kvmd.watching : 0) + 1 : kvmd.watching;
	if (kvmd.model[0])
		snprintf(st->model, sizeof(st->model), "%s", kvmd.model);
	pthread_mutex_unlock(&kvmd_lock);
}

static bool port_listens(int port)
{
	struct sockaddr_in addr = { .sin_family = AF_INET, .sin_port = htons(port) };
	int fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
	bool ok;

	if (fd < 0)
		return false;
	addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	ok = connect(fd, (struct sockaddr *)&addr, sizeof(addr)) == 0;
	close(fd);
	return ok;
}

void sources_poll_slow(struct state *st)
{
	read_hdmi(st);
	read_hdmi_out(st);
	take_kvmd(st);
	if (!st->web_ready)
		st->web_ready = port_listens(443);
}
