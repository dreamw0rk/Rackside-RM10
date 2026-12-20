#include "preview.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pwd.h>
#include <pthread.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
/* jpeglib.h needs FILE and size_t declared before it. */
#include <jpeglib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#include "http.h"
#include "logic.h"
#include "pvshm.h"

#define KVMD_SOCK "/run/kvmd/kvmd.sock"
#define STREAMER_SOCK "/run/kvmd/ustreamer.sock"
#define PERIOD_MS 500           /* the snapshot fallback: about 2 frames a second */
#define PREVIEW_FILE "/run/rm10-preview/picture"  /* the small frame the streamer writes (--preview-sink) */
#define CLIENT_FILE "/run/rm10-screen/preview-client"  /* our time, which the streamer reads (--preview-client-file) */
#define ML_LEASE_FILE "/run/rm10-moonlight/state/hdmi.lease"
#define ML_RGB_MARKER "/run/systemd/system/rm10-isp.service.d/95-rgb.conf"
#define STREAMER_USER "kvmd"   /* whose the picture file must be */
#define SHM_PERIOD_MS 66        /* about 15 frames a second */
#define JPEG_MAX (8u << 20)     /* a 4K frame is under 1 MB */

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t wake = PTHREAD_COND_INITIALIZER;
static bool wanted;
static unsigned frame_seq;
static uint32_t frame[PREVIEW_W * PREVIEW_H];
static uint32_t work[PREVIEW_W * PREVIEW_H];

static uint64_t now_ms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint64_t)ts.tv_sec * 1000 + (uint64_t)ts.tv_nsec / 1000000;
}

/* ---- kvmd's websocket: open with stream=1, kvmd runs the streamer while it stays open ---- */

struct ws {
	int fd;
	unsigned char buf[65536];
	size_t len;
	size_t skip;                /* bytes of an oversized frame still to drop */
};

static void base64(char *out, const unsigned char *in, size_t n)
{
	static const char abc[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
	size_t i;

	for (i = 0; i + 2 < n; i += 3) {
		*out++ = abc[in[i] >> 2];
		*out++ = abc[(in[i] & 3) << 4 | in[i + 1] >> 4];
		*out++ = abc[(in[i + 1] & 15) << 2 | in[i + 2] >> 6];
		*out++ = abc[in[i + 2] & 63];
	}
	if (n - i == 1) {
		*out++ = abc[in[i] >> 2];
		*out++ = abc[(in[i] & 3) << 4];
		*out++ = '=';
		*out++ = '=';
	}
	*out = '\0';
}

static void random_bytes(unsigned char *out, size_t n)
{
	int fd = open("/dev/urandom", O_RDONLY | O_CLOEXEC);

	if (fd < 0 || read(fd, out, n) != (ssize_t)n) {
		size_t i;

		for (i = 0; i < n; i++)
			out[i] = (unsigned char)rand();
	}
	if (fd >= 0)
		close(fd);
}

static bool ws_open(struct ws *ws)
{
	struct sockaddr_un addr = { .sun_family = AF_UNIX };
	struct timeval tv = { .tv_sec = 3 };
	unsigned char key[16];
	char key64[32], req[512];
	char *end;
	ssize_t n;

	ws->len = ws->skip = 0;
	ws->fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
	if (ws->fd < 0)
		return false;
	strcpy(addr.sun_path, KVMD_SOCK);
	setsockopt(ws->fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
	setsockopt(ws->fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
	if (connect(ws->fd, (struct sockaddr *)&addr, sizeof(addr)) < 0)
		goto fail;
	random_bytes(key, sizeof(key));
	base64(key64, key, sizeof(key));
	snprintf(req, sizeof(req),
		 "GET /ws?stream=1 HTTP/1.1\r\nHost: localhost\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
		 "Sec-WebSocket-Key: %s\r\nSec-WebSocket-Version: 13\r\n\r\n", key64);
	if (write(ws->fd, req, strlen(req)) != (ssize_t)strlen(req))
		goto fail;
	/* The answer's head; anything after it is the first frames. */
	while (ws->len < sizeof(ws->buf) - 1) {
		n = read(ws->fd, ws->buf + ws->len, sizeof(ws->buf) - 1 - ws->len);
		if (n <= 0)
			goto fail;
		ws->len += (size_t)n;
		ws->buf[ws->len] = '\0';
		end = strstr((char *)ws->buf, "\r\n\r\n");
		if (end) {
			size_t head = (size_t)(end + 4 - (char *)ws->buf);

			if (strncmp((char *)ws->buf, "HTTP/1.1 101", 12))
				goto fail;
			memmove(ws->buf, ws->buf + head, ws->len - head);
			ws->len -= head;
			return true;
		}
	}
fail:
	close(ws->fd);
	ws->fd = -1;
	return false;
}

static void ws_close(struct ws *ws)
{
	if (ws->fd >= 0)
		close(ws->fd);
	ws->fd = -1;
}

/* Header plus payload of the frame at buf, which holds at least its header. */
static size_t frame_total(const unsigned char *buf)
{
	unsigned char b1 = buf[1] & 0x7f;
	size_t n = b1, i;

	if (b1 == 126)
		return 4 + ((size_t)buf[2] << 8 | buf[3]);
	if (b1 == 127) {
		for (n = 0, i = 2; i < 10; i++)
			n = n << 8 | buf[i];
		return 10 + n;
	}
	return 2 + n;
}

/* Reads what arrived for up to wait_ms, answers pings; false when the connection is gone. */
static bool ws_service(struct ws *ws, int wait_ms)
{
	uint64_t until = now_ms() + (uint64_t)wait_ms;

	for (;;) {
		struct pollfd pfd = { .fd = ws->fd, .events = POLLIN };
		int left = (int)(until > now_ms() ? until - now_ms() : 0), op;
		size_t off, n, size;
		ssize_t got;

		if (poll(&pfd, 1, left) <= 0)
			return pfd.revents == 0;
		if (ws->len >= sizeof(ws->buf))
			return false;
		got = read(ws->fd, ws->buf + ws->len, sizeof(ws->buf) - ws->len);
		if (got < 0 && errno == EINTR)
			continue;
		if (got <= 0)
			return false;
		ws->len += (size_t)got;
		for (;;) {
			if (ws->skip) {
				size_t drop = ws->skip < ws->len ? ws->skip : ws->len;

				memmove(ws->buf, ws->buf + drop, ws->len - drop);
				ws->len -= drop;
				ws->skip -= drop;
				if (ws->skip)
					break;
			}
			size = ws_frame_parse(ws->buf, ws->len, &op, &off, &n);
			if (size == WS_BAD)
				return false;
			if (!size) {
				if (ws->len < sizeof(ws->buf))
					break;
				/* A frame bigger than the buffer (kvmd's keymaps): drop it as it streams by. */
				ws->skip = frame_total(ws->buf);
				continue;
			}
			if (op == WS_CLOSE)
				return false;
			if (op == WS_PING) {
				unsigned char out[131], mask[4];

				random_bytes(mask, sizeof(mask));
				if (write(ws->fd, out, ws_frame_make(out, WS_PONG, ws->buf + off, n, mask)) < 0)
					return false;
			}
			memmove(ws->buf, ws->buf + size, ws->len - size);
			ws->len -= size;
		}
	}
}

/* ---- the frame: the streamer's JPEG, scaled down while decoding, fitted to the preview ---- */

struct jerr {
	struct jpeg_error_mgr mgr;
	jmp_buf jump;
};

static void jpeg_fail(j_common_ptr cinfo)
{
	longjmp(((struct jerr *)cinfo->err)->jump, 1);
}

static bool decode(const unsigned char *jpeg, size_t len, uint32_t *out)
{
	struct jpeg_decompress_struct cinfo;
	struct jerr err;
	unsigned char *volatile pix = NULL; /* assigned after setjmp: volatile, or the longjmp may lose it */
	int x, y, fx, fy, fw, fh;
	volatile bool ok = false;

	cinfo.err = jpeg_std_error(&err.mgr);
	err.mgr.error_exit = jpeg_fail;
	if (setjmp(err.jump)) {
		jpeg_destroy_decompress(&cinfo);
		free(pix);
		return false;
	}
	jpeg_create_decompress(&cinfo);
	jpeg_mem_src(&cinfo, jpeg, (unsigned long)len);
	jpeg_read_header(&cinfo, TRUE);
	cinfo.scale_num = 1;
	cinfo.scale_denom = (unsigned)jpeg_scale_denom((int)cinfo.image_width, (int)cinfo.image_height,
						      PREVIEW_W, PREVIEW_H);
	cinfo.out_color_space = JCS_EXT_BGRX;  /* = XRGB8888 in memory, little endian */
	cinfo.dct_method = JDCT_IFAST;
	jpeg_start_decompress(&cinfo);
	pix = malloc((size_t)cinfo.output_width * cinfo.output_height * 4);
	if (pix) {
		while (cinfo.output_scanline < cinfo.output_height) {
			JSAMPROW row = pix + (size_t)cinfo.output_scanline * cinfo.output_width * 4;

			jpeg_read_scanlines(&cinfo, &row, 1);
		}
		/* Fit inside, black around; bilinear, the step is under 2 after the decoder's scaling. */
		fit_inside((int)cinfo.output_width, (int)cinfo.output_height, PREVIEW_W, PREVIEW_H, &fx, &fy, &fw, &fh);
		memset(out, 0, sizeof(uint32_t) * PREVIEW_W * PREVIEW_H);
		for (y = 0; y < fh; y++) {
			int sy = (int)(((long long)y * 2 + 1) * (cinfo.output_height * 256) / (fh * 2)) - 128;
			int y0 = sy < 0 ? 0 : sy >> 8, wy = sy < 0 ? 0 : sy & 255;
			int y1 = y0 + 1 < (int)cinfo.output_height ? y0 + 1 : y0;

			for (x = 0; x < fw; x++) {
				int sx = (int)(((long long)x * 2 + 1) * (cinfo.output_width * 256) / (fw * 2)) - 128;
				int x0 = sx < 0 ? 0 : sx >> 8, wx = sx < 0 ? 0 : sx & 255;
				int x1 = x0 + 1 < (int)cinfo.output_width ? x0 + 1 : x0;
				const unsigned char *a = pix + ((size_t)y0 * cinfo.output_width + x0) * 4;
				const unsigned char *b = pix + ((size_t)y0 * cinfo.output_width + x1) * 4;
				const unsigned char *c = pix + ((size_t)y1 * cinfo.output_width + x0) * 4;
				const unsigned char *d = pix + ((size_t)y1 * cinfo.output_width + x1) * 4;
				uint32_t px = 0xFF000000u;
				int k;

				for (k = 0; k < 3; k++) {
					int top = a[k] * (256 - wx) + b[k] * wx, bottom = c[k] * (256 - wx) + d[k] * wx;

					px |= (uint32_t)((top * (256 - wy) + bottom * wy) >> 16) << (8 * k);
				}
				out[(size_t)(fy + y) * PREVIEW_W + fx + x] = px;
			}
		}
		ok = true;
	}
	jpeg_finish_decompress(&cinfo);
	jpeg_destroy_decompress(&cinfo);
	free(pix);
	return ok;
}

static bool still_wanted(void)
{
	bool on;

	pthread_mutex_lock(&lock);
	on = wanted;
	pthread_mutex_unlock(&lock);
	return on;
}

/* ---- the streamer's small frame: its file mapped, read with the seqlock ---- */

struct shm {
	const void *map;        /* read only: nothing the streamer's group can do reaches what we write */
	size_t size;
	struct stat id;         /* of the file mapped: its st_dev and st_ino */
};

static void shm_close(struct shm *shm)
{
	if (shm->map)
		munmap((void *)shm->map, shm->size);
	shm->map = NULL;
}

/* The user the streamer runs as, looked up once. */
static bool streamer_uid(uid_t *uid)
{
	static bool known;
	static uid_t cached;

	if (!known) {
		const struct passwd *pw = getpwnam(STREAMER_USER);

		if (!pw)
			return false;
		cached = pw->pw_uid;
		known = true;
	}
	*uid = cached;
	return true;
}

/* Maps the picture file, read only and no more than the frame; false until the streamer made a good one. */
static bool shm_open_file(struct shm *shm)
{
	const size_t need = PVSHM_HEADER + (size_t)PREVIEW_W * PREVIEW_H * 4;
	struct stat st;
	uid_t uid;
	void *map;
	int fd;

	if (!streamer_uid(&uid))
		return false;
	fd = open(PREVIEW_FILE, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);  /* a FIFO there must not block us */
	if (fd < 0)
		return false;
	if (fstat(fd, &st) < 0 || !pvshm_file_ok(&st, uid, need)) {
		close(fd);
		return false;
	}
	map = mmap(NULL, need, PROT_READ, MAP_SHARED, fd, 0);
	close(fd);
	if (map == MAP_FAILED)
		return false;
	if (!pvshm_valid(map, need, PREVIEW_W, PREVIEW_H)) {
		munmap(map, need);
		return false;
	}
	shm->map = map;
	shm->size = need;
	shm->id = st;
	return true;
}

/* Tells the streamer someone watches (it makes frames for 2 s after this). The file is ours, in a folder
 * of ours; the streamer reads it with pread, and only if it is a regular file of ours. */
static void client_touch(int *fd, uint64_t now)
{
	if (*fd < 0)
		*fd = open(CLIENT_FILE, O_WRONLY | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0644);
	if (*fd >= 0 && pwrite(*fd, &now, sizeof(now), 0) != (ssize_t)sizeof(now)) {
		close(*fd);
		*fd = -1;
	}
}

static void publish(void)
{
	pthread_mutex_lock(&lock);
	memcpy(frame, work, sizeof(frame));
	frame_seq++;
	pthread_mutex_unlock(&lock);
}

/* The streamer without --preview-sink: one JPEG from its socket, decoded. */
static void snapshot_step(void)
{
	unsigned char *jpeg;
	size_t len;

	if (http_unix_get_bytes(STREAMER_SOCK, "/snapshot", &jpeg, &len, JPEG_MAX, 3) == 200 && decode(jpeg, len, work))
		publish();
	free(jpeg);
}

static bool ml_capture_active(void)
{
	return access(ML_LEASE_FILE, F_OK) == 0 || access(ML_RGB_MARKER, F_OK) == 0;
}

static void *worker(void *arg)
{
	struct ws ws = { .fd = -1 };
	struct shm shm = { 0 };
	int client = -1;
	uint64_t session, last_new, opened = 0;
	uint32_t last_seq;

	for (;;) {
		pthread_mutex_lock(&lock);
		while (!wanted)
			pthread_cond_wait(&wake, &lock);
		pthread_mutex_unlock(&lock);

		/* Never open /ws?stream=1 while Moonlight DVBM/RGB holds HDMI capture: ustreamer blocks on flock. */
		if (ml_capture_active()) {
			ws_close(&ws);
			usleep(500 * 1000);
			continue;
		}
		if (ws.fd < 0 && !ws_open(&ws)) {
			usleep(1000 * 1000);
			continue;
		}
		/* A frame made before this moment is the last run's, left in the file. */
		session = now_ms();
		last_new = session;
		last_seq = 0;
		while (still_wanted()) {
			uint64_t start = now_ms(), spent;
			uint32_t seq;
			int period = SHM_PERIOD_MS;

			bool got_new = false;
			unsigned act;

			if (ml_capture_active()) {
				ws_close(&ws);
				break;
			}
			client_touch(&client, start);
			if (!shm.map && shm_open_file(&shm)) {
				opened = start;
				last_seq = 0;   /* a new file counts its frames from the start */
			}
			/* The picture only when the streamer made a new one: a still screen is still a frame a second
			 * at least, so the live rate is the streamer's. */
			if (shm.map && pvshm_read(shm.map, PREVIEW_W, PREVIEW_H, work, session, &seq, NULL) && seq != last_seq)
				got_new = true;
			if (shm.map && !got_new) {
				/* Each run of the streamer makes a new file: when the path leads to another one, take it now,
				 * not after the wait for a frame that will never come in the old one. */
				struct stat now_st;

				if (lstat(PREVIEW_FILE, &now_st) < 0 || !pvshm_same_file(&shm.id, &now_st)) {
					shm_close(&shm);
					if (shm_open_file(&shm)) {
						opened = start;
						last_seq = 0;
						if (pvshm_read(shm.map, PREVIEW_W, PREVIEW_H, work, session, &seq, NULL))
							got_new = true;
					}
				}
			}
			act = pv_step(start, shm.map != NULL, got_new, last_new, opened);
			if (act & PV_PUBLISH) {
				last_seq = seq;
				last_new = start;
				publish();
			}
			if (act & PV_REOPEN)
				shm_close(&shm);
			if (act & PV_FALLBACK) {
				/* No preview file, or no frames in it: this streamer is older. */
				snapshot_step();
				/* It can take seconds: the streamer must not think nobody watches meanwhile. */
				client_touch(&client, now_ms());
				period = PERIOD_MS;
			}
			/* The streamer takes a moment to start: wait on the websocket meanwhile (and answer pings). */
			spent = now_ms() - start;
			if (!ws_service(&ws, spent < (uint64_t)period ? (int)((uint64_t)period - spent) : 0)) {
				ws_close(&ws);
				break;
			}
		}
		shm_close(&shm);
		/* Closing the websocket lets kvmd stop the streamer when nobody else watches. */
		if (!still_wanted())
			ws_close(&ws);
	}
	return NULL;
}

void preview_init(void)
{
	pthread_t t;

	pthread_create(&t, NULL, worker, NULL);
	pthread_detach(t);
}

void preview_want(bool on)
{
	pthread_mutex_lock(&lock);
	wanted = on;
	pthread_cond_signal(&wake);
	pthread_mutex_unlock(&lock);
}

bool preview_take(uint32_t *dst, unsigned *seq)
{
	bool fresh;

	pthread_mutex_lock(&lock);
	fresh = frame_seq != *seq;
	if (fresh) {
		memcpy(dst, frame, sizeof(frame));
		*seq = frame_seq;
	}
	pthread_mutex_unlock(&lock);
	return fresh;
}
