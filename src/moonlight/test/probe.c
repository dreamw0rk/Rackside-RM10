// Headless macOS measurement client using upstream moonlight-common-c.
#include "Limelight.h"
#include <CoreMedia/CoreMedia.h>
#include <VideoToolbox/VideoToolbox.h>
#include <arpa/inet.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef RM10_ADAPTIVE
#include "moon-client.h"
#endif
static VTDecompressionSessionRef vt;
static CMVideoFormatDescriptionRef fmt;
static FILE *stats;
static int synth;
// Optional recording only for the authenticated, synthetic benchmark fixture.
// Keep AUs in RAM until the timing window ends. Drop on overflow or error.
static uint8_t *fixture;
static size_t used;
enum { LIMIT = 192 << 20 };
int start_fixture(void) {
  if (!synth || fixture) return -1;
  used = 0;
  fixture = malloc(LIMIT);
  return fixture ? 0 : -1;
}
int finish_fixture(const char *name) {
  if (!synth || !fixture || !used || used > LIMIT) return -1;
  FILE *out = fopen(name, "wb");
  if (!out) return -1;
  int failed = fwrite(fixture,1,used,out) != used;
  return fclose(out) || failed;
}
static atomic_int count, errors, ended, pixels_w, pixels_h;
int decoded_width(void) { return pixels_w; }
int decoded_height(void) { return pixels_h; }
static uint64_t now(void) {
  return clock_gettime_nsec_np(CLOCK_MONOTONIC) / 1000;
}
// Optional round-trip pointer probe. Only the last two 48x48 luma windows
// stay in memory. An event must change both the old and new cursor locations.
static atomic_int watch_enabled, background_hits;
static _Atomic uint64_t pending, latency;
static uint8_t previous[2][48][48];
static int ready;
void pointer_watch(void) { watch_enabled = 1; }
void pointer_arm(void) {
  latency = 0;
  pending = now();
}
uint64_t pointer_result(void) {
  pending = 0;
  return latency;
}
int pointer_background(void) { return background_hits; }
static void detect_motion(CVImageBufferRef image, uint64_t at) {
  OSType type = CVPixelBufferGetPixelFormatType(image);
  size_t w = CVPixelBufferGetWidth(image), h = CVPixelBufferGetHeight(image);
  if ((type != kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange &&
       type != kCVPixelFormatType_420YpCbCr8BiPlanarFullRange) ||
      !((w == 1920 && (h == 1080 || h == 1200)) || ((w == 2560 || w == 2304) && h == 1440)))
    return;
  if (CVPixelBufferLockBaseAddress(image, kCVPixelBufferLock_ReadOnly))
    return;
  const uint8_t *y = CVPixelBufferGetBaseAddressOfPlane(image, 0);
  size_t stride = CVPixelBufferGetBytesPerRowOfPlane(image, 0);
  int delta[2] = {0};
  for (int k = 0; k < 2; k++) {
    for (int j = 0; j < 48; j++) {
      const uint8_t *row = y + (h / 2 - 16 + j) * stride + (w / 2 - 48) + 64 * k;
      for (int x = 0; x < 48; x++) {
        if (abs((int)row[x] - previous[k][j][x]) > 30)
          delta[k]++;
        previous[k][j][x] = row[x];
      }
    }
  }
  CVPixelBufferUnlockBaseAddress(image, kCVPixelBufferLock_ReadOnly);
  uint64_t start = pending;
  if (ready && delta[0] >= 16 && delta[1] >= 16 && delta[0] < 1200 &&
      delta[1] < 1200) {
    if (start && at > start && at - start < 300000) {
      if (atomic_compare_exchange_strong(&pending, &start, 0))
        latency = at - start;
    } else if (!start)
      background_hits++;
  }
  ready = 1;
}
// Explicit test-chart mode only. Sample small flat patches directly from the
// decoded NV12 planes, no screenshots. Drop any unrecognised grey signature.
static atomic_int chart_enabled, chart_count;
static uint8_t patches[3][72];
void enable_chart(void) { chart_enabled = 1; }
int chart_read(uint8_t *out) {
  if (chart_count != 3) return 0;
  for (int i=0; i<72; ++i) {
    int a=patches[0][i], b=patches[1][i], c=patches[2][i];
    if (abs(a-b)>5 || abs(a-c)>5 || abs(b-c)>5) return 0;
    out[i] = (a+b+c+1)/3;
  }
  return 1;
}
static void chart_sample(CVImageBufferRef image) {
  OSType type = CVPixelBufferGetPixelFormatType(image);
  if (chart_count >= 3 ||
      (type != kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange &&
       type != kCVPixelFormatType_420YpCbCr8BiPlanarFullRange) ||
      CVPixelBufferGetWidth(image) != 2304 || CVPixelBufferGetHeight(image) != 1440 ||
      CVPixelBufferGetPlaneCount(image) != 2 ||
      CVPixelBufferLockBaseAddress(image, kCVPixelBufferLock_ReadOnly)) return;
  uint8_t sample[72];
  const int grey[6]={0,255,32,224,96,160};
  const uint8_t *y=CVPixelBufferGetBaseAddressOfPlane(image,0);
  const uint8_t *uv=CVPixelBufferGetBaseAddressOfPlane(image,1);
  size_t sy=CVPixelBufferGetBytesPerRowOfPlane(image,0), suv=CVPixelBufferGetBytesPerRowOfPlane(image,1);
  if (!y || !uv || sy<2304 || suv<2304) goto done;
  for(int i=0;i<24;i++) {
    int left=(i%6)*384+176, top=(i/6)*360+164;
    unsigned l=0, u=0, v=0;
    for(int row=0;row<32;row++) {
      const uint8_t *a=y+(top+row)*sy+left;
      for(int x=0;x<32;x++) l+=a[x];
    }
    for(int row=0;row<16;row++) {
      const uint8_t *a=uv+(top/2+row)*suv+left;
      for(int x=0;x<32;x+=2) {u+=a[x]; v+=a[x+1];}
    }
    sample[3*i]=(l+512)/1024;
    sample[3*i+1]=(u+128)/256;
    sample[3*i+2]=(v+128)/256;
    if (i<6 && (abs(sample[3*i]-grey[i])>26 ||
        abs(sample[3*i+1]-128)>8 || abs(sample[3*i+2]-128)>8)) goto done;
  }
  memcpy(patches[chart_count],sample,sizeof(sample));
  ++chart_count;
done:
  CVPixelBufferUnlockBaseAddress(image,kCVPixelBufferLock_ReadOnly);
}

// Metadata only. Never map a decoded picture or log NAL payloads.
static atomic_int color_seen;
static void color_tag(const char *name, CFTypeRef value) {
  char label[96];
  if (value && CFGetTypeID(value) == CFStringGetTypeID() &&
      CFStringGetCString(value, label, sizeof(label), kCFStringEncodingUTF8))
    fprintf(stderr, " %s=%s", name, label);
  else
    fprintf(stderr, " %s=unspecified", name);
}
static void image_tag(CVImageBufferRef image, const char *name, CFStringRef key) {
  CFTypeRef value = CVBufferCopyAttachment(image, key, NULL);
  color_tag(name, value);
  if (value) CFRelease(value);
}
static void color_info(CVImageBufferRef image) {
  OSType p = CVPixelBufferGetPixelFormatType(image);
  fprintf(stderr, "VT metadata pixel=%c%c%c%c", (char)(p>>24), (char)(p>>16),
          (char)(p>>8), (char)p);
  image_tag(image, "primaries", kCVImageBufferColorPrimariesKey);
  image_tag(image, "transfer", kCVImageBufferTransferFunctionKey);
  image_tag(image, "matrix", kCVImageBufferYCbCrMatrixKey);
  fprintf(stderr, "\n");
}
static void output(void *ref, void *ctx, OSStatus s, VTDecodeInfoFlags flags,
                   CVImageBufferRef image, CMTime t, CMTime d) {
  if (!s && image) {
    *(uint64_t *)ctx = now();
#ifdef RM10_ADAPTIVE
    if(current_frame) CVPixelBufferRelease(current_frame);
    current_frame=CVPixelBufferRetain(image);
#endif
    pixels_w = (int)CVPixelBufferGetWidth(image);
    pixels_h = (int)CVPixelBufferGetHeight(image);
    if (!atomic_load(&color_seen) && !atomic_exchange(&color_seen, 1))
      color_info(image);
    if (chart_enabled && count >= 10 && count % 15 == 10) chart_sample(image);
    if (watch_enabled)
      detect_motion(image, *(uint64_t *)ctx);
  }
}
void reset_decoder(void) {
#ifdef RM10_ADAPTIVE
  detail_reset();
#endif
  free(fixture);
  fixture = NULL;
  used = 0;
  if (vt) {
    VTDecompressionSessionInvalidate(vt);
    CFRelease(vt);
    vt = NULL;
  }
  chart_count = chart_enabled = 0;
  memset(patches, 0, sizeof(patches));
  watch_enabled = 0;
  pending = latency = 0;
  ready = 0;
  background_hits = 0;
  memset(previous, 0, sizeof(previous));
  if (fmt) {
    CFRelease(fmt);
    fmt = NULL;
  }
  if (stats) {
    fclose(stats);
    stats = NULL;
  }
}
void recording(const char *file, int test) {
  reset_decoder();
  stats = fopen(file ? file : "/dev/null", "w");
#ifdef RM10_ADAPTIVE
  if (file) detail_open(file);
#endif
  synth = test;
  count = errors = ended = pixels_w = pixels_h = 0;
}
static int setup(int vf, int w, int h, int fps, void *p, int f) {
  fprintf(stderr, "format=%x %dx%d@%d\n", vf, w, h, fps);
  return vf == VIDEO_FORMAT_H265 ? 0 : -1;
}
static int find_start(const uint8_t *p, int i, int n) {
  for (; i + 3 < n; i++)
    if (!p[i] && !p[i + 1] && (p[i + 2] == 1 || (!p[i + 2] && p[i + 3] == 1)))
      return i;
  return n;
}
static OSStatus configure(const uint8_t **ps, size_t *lens) {
  CMVideoFormatDescriptionRef nf = NULL;
  OSStatus s = CMVideoFormatDescriptionCreateFromHEVCParameterSets(
      NULL, 3, ps, lens, 4, NULL, &nf);
  if (s)
    return s;
  if (fmt && CFEqual(fmt, nf) && vt) {
    CFRelease(nf);
    return 0;
  }
  if (vt) {
    VTDecompressionSessionInvalidate(vt);
    CFRelease(vt);
    vt = NULL;
  }
  if (fmt)
    CFRelease(fmt);
  fmt = nf;
  atomic_store(&color_seen, 0);
  CFTypeRef range = CMFormatDescriptionGetExtension(fmt, kCMFormatDescriptionExtension_FullRangeVideo);
  fprintf(stderr, "HEVC metadata full_range=%s", !range ? "unspecified" :
          CFEqual(range, kCFBooleanTrue) ? "yes" : "no");
  color_tag("primaries", CMFormatDescriptionGetExtension(fmt, kCMFormatDescriptionExtension_ColorPrimaries));
  color_tag("transfer", CMFormatDescriptionGetExtension(fmt, kCMFormatDescriptionExtension_TransferFunction));
  color_tag("matrix", CMFormatDescriptionGetExtension(fmt, kCMFormatDescriptionExtension_YCbCrMatrix));
  fprintf(stderr, "\n");
  VTDecompressionOutputCallbackRecord cb = {output, NULL};
  CFMutableDictionaryRef hw =
      CFDictionaryCreateMutable(NULL, 1, &kCFTypeDictionaryKeyCallBacks,
                                &kCFTypeDictionaryValueCallBacks);
  CFDictionarySetValue(
      hw, kVTVideoDecoderSpecification_RequireHardwareAcceleratedVideoDecoder,
      kCFBooleanTrue);
  s = VTDecompressionSessionCreate(NULL, fmt, hw, NULL, &cb, &vt);
  CFRelease(hw);
  if (s)
    return s;
  CFTypeRef accelerated = NULL;
  s = VTSessionCopyProperty(
      vt, kVTDecompressionPropertyKey_UsingHardwareAcceleratedVideoDecoder,
      NULL, &accelerated);
  int confirmed = !s && accelerated && CFEqual(accelerated, kCFBooleanTrue);
  if (accelerated)
    CFRelease(accelerated);
  fprintf(stderr, "HEVC VideoToolbox hardware=%d status=%d\n", confirmed, s);
  if (!confirmed) {
    VTDecompressionSessionInvalidate(vt);
    CFRelease(vt);
    vt = NULL;
    return s ? s : kVTVideoDecoderNotAvailableNowErr;
  }
  VTSessionSetProperty(vt, kVTDecompressionPropertyKey_RealTime,
                       kCFBooleanTrue);
  return 0;
}
static int process(const uint8_t *au, int size, int num, uint64_t arrived,
                   int host) {
  if (size < 6 || size > 8388608)
    return DR_NEED_IDR;
  uint8_t *buf = malloc((size_t)size * 2);
  if (!buf)
    return DR_NEED_IDR;
#ifdef RM10_ADAPTIVE
  requested_id=0;
  side_size=0;
#endif
  const uint8_t *ps[3] = {0};
  size_t lens[3] = {0};
  while (size > 5 && !au[size - 1])
    size--; // HEVC Annex B RTP padding
  int len = 0, i = find_start(au, 0, size);
  while (i < size) {
    int off = i + (au[i + 2] == 1 ? 3 : 4);
    if (off + 2 > size)
      break;
    int next = find_start(au, off + 2, size);
    int type = (au[off] >> 1) & 63;
    size_t n = next - off;
#ifdef RM10_ADAPTIVE
    if (type==40 && read_detail(au+off,n,&requested_id,side_au,&side_size)) {
      i=next;
      continue;
    }
#endif
    if (type >= 32 && type <= 34) {
      ps[type - 32] = au + off;
      lens[type - 32] = n;
    } else {
      uint32_t v = htonl(n);
      memcpy(buf + len, &v, 4);
      memcpy(buf + len + 4, au + off, n);
      len += 4 + n;
    }
    i = next;
  }
  OSStatus s = 0;
  if (ps[0] && ps[1] && ps[2])
    s = configure(ps, lens);
  if (!vt || !len || !stats)
    s = s ? s : -1;
  CMBlockBufferRef bb = NULL;
  CMSampleBufferRef sample = NULL;
  uint64_t start = now(), done = 0;
  if (!s)
    s = CMBlockBufferCreateWithMemoryBlock(NULL, buf, len, kCFAllocatorNull,
                                           NULL, 0, len, 0, &bb);
  size_t z = len;
  if (!s)
    s = CMSampleBufferCreateReady(NULL, bb, fmt, 1, 0, NULL, 1, &z, &sample);
  if (!s)
    s = VTDecompressionSessionDecodeFrame(vt, sample, 0, &done, NULL);
  if (!s && !done)
    s = VTDecompressionSessionWaitForAsynchronousFrames(vt);
  if (sample)
    CFRelease(sample);
  if (bb)
    CFRelease(bb);
  free(buf);
  if (s || !done) {
    if (errors++ < 3)
      fprintf(stderr, "VT error %d frame %d\n", s, num);
    return DR_NEED_IDR;
  }
#ifdef RM10_ADAPTIVE
  int enhanced=detail_finish(num,&done);
  if (display_sink) display_sink(current_frame,enhanced?uv422:NULL);
#endif
  count++;
  fprintf(stats, "%d %llu %llu %llu %d %d ", num, arrived, start, done, host,
          size);
  // Synthetic fixtures only. Live runs record strictly timings and lengths.
  if (synth && size >= 24) {
    for (i = size - 24; i < size; i++)
      fprintf(stats, "%02x", au[i]);
  } else
    fputc('-', stats);
  fputc('\n', stats);
  return DR_OK;
}
static void record_fixture(const uint8_t *data, size_t n, int status) {
  if (synth && fixture && status == DR_OK) {
    if (used + n <= LIMIT)
      memcpy(fixture + used, data, n);
    used += n;
  }
}
int direct(const uint8_t *au, int n, int num) {
  int status = process(au, n, num, now(), 0);
  record_fixture(au, n, status);
  return status;
}
#ifdef RM10_METAL_PIPE
#include "metal_pipe.h"
#endif
static int submit(PDECODE_UNIT d) {
  uint64_t t = now();
  if (d->fullLength < 1 || d->fullLength > 8388608)
    return DR_NEED_IDR;
#ifdef RM10_METAL_PIPE
  if (metal_fd >= 0) return metal_forward(d);
#endif
  uint8_t *data = malloc(d->fullLength);
  if (!data)
    return DR_NEED_IDR;
  int n = 0;
  for (PLENTRY l = d->bufferList; l; l = l->next) {
    if (l->length < 0 || l->length > d->fullLength - n) {
      free(data);
      return DR_NEED_IDR;
    }
    memcpy(data + n, l->data, l->length);
    n += l->length;
  }
  int r = process(data, n, d->frameNumber, t, d->frameHostProcessingLatency);
  record_fixture(data, n, r);
  free(data);
  return r;
}
static int ai(int cfg, const POPUS_MULTISTREAM_CONFIGURATION op, void *p,
              int f) {
  return 0;
}
static void audio(char *data, int len) {}
static void terminated(int e) {
  ended = e ? e : 1;
  fprintf(stderr, "connection ended %d\n", e);
}
static void logger(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vfprintf(stderr, fmt, ap);
  va_end(ap);
}
int connect_ml(const char *ip, const char *app, const char *gfe,
               const char *url, int modes, const char *key, uint32_t id, int width, int height, int kbps) {
  SERVER_INFORMATION si;
  STREAM_CONFIGURATION sc;
  CONNECTION_LISTENER_CALLBACKS cb;
  DECODER_RENDERER_CALLBACKS video;
  AUDIO_RENDERER_CALLBACKS sound;
  LiInitializeServerInformation(&si);
  LiInitializeStreamConfiguration(&sc);
  LiInitializeConnectionCallbacks(&cb);
  LiInitializeVideoCallbacks(&video);
  LiInitializeAudioCallbacks(&sound);
  LiSetLoggingCallback(logger);
  si.address = ip;
  si.serverInfoAppVersion = app;
  si.serverInfoGfeVersion = gfe;
  si.rtspSessionUrl = url;
  si.serverCodecModeSupport = modes;
  sc.width = width;
  sc.height = height;
  sc.fps = 60;
  sc.bitrate = kbps;
  sc.packetSize = 1200;
  sc.supportedVideoFormats = VIDEO_FORMAT_H265;
  sc.streamingRemotely = STREAM_CFG_LOCAL;
  sc.audioConfiguration = AUDIO_CONFIGURATION_STEREO;
  sc.encryptionFlags = ENCFLG_ALL;
  sc.clientRefreshRateX100 = 6000;
  sc.colorSpace = COLORSPACE_REC_709;
  memcpy(sc.remoteInputAesKey, key, 16);
  id = htonl(id);
  memcpy(sc.remoteInputAesIv, &id, 4);
  cb.connectionTerminated = terminated;
  video.setup = setup;
  video.submitDecodeUnit = submit;
  sound.init = ai;
  sound.decodeAndPlaySample = audio;
  return LiStartConnection(&si, &sc, &cb, &video, &sound, NULL, 0, NULL, 0);
}
int decoded_count(void) { return count; }
int alive(void) { return !ended; }
int stop_ml(void) {
  RTP_VIDEO_STATS st = {0};
  uint32_t rtt = 0, jit = 0;
  LiGetRTPVideoStats(&st);
  LiGetEstimatedRttInfo(&rtt, &jit);
  LiStopConnection();
  fprintf(stderr,
          "VT decoded=%d errors=%d video=%u FEC=%u repaired=%u failures=%u "
          "RTT=%u+-%ums\n",
          count, errors, st.packetCountVideo, st.packetCountFec,
          st.packetCountFecRecovered, st.packetCountFecFailed, rtt, jit);
  return count;
}
