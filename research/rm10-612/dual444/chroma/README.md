# RGB888 detail scheduling on RM10

This experiment targets the 2304 × 1440 SDR RGB capture path. The normal sender has neither benchmark phases nor an RKNN dependency. The HEVC main picture stays on the existing RKCIF → DMA-BUF → VEPU511 path. Existing Prizma clients can decode the optional detail pictures and tile masks.

## What runs

Each character in a sender name selects one 12-second phase. Capture, main encoder and client connection stay open. At each boundary, join the old job, retire the cache and force fresh detail announcements.

| Phase | Main picture | Color detail |
| --- | --- | --- |
| 0 | RGB DMA-BUF | Disabled |
| 1 | RGB DMA-BUF | Existing four-worker NEON transform and match |
| 2 | RGB DMA-BUF | Exercise the second encoder with existing bytes at 2 Hz. Never attach these pictures |
| 3 | RGB DMA-BUF | Wait for RGA, RKNN and NEON output packing on each processed frame |
| 4 | RGB DMA-BUF | Background NEON snapshot, exact RGB tile check on every frame |
| 5 | RGB DMA-BUF | Background RGA and RKNN snapshot, same exact tile check |

For 4 and 5, retain the original capture slot while its snapshot is pending and while its result is current. Up to two of six slots are pinned. Each 64 × 32 tile must still match every original RGB byte to receive color detail. Changed tiles use current base chroma. The refresh policy caps new detail pictures at two per second. An eligible tile count does not measure image fidelity.

The NPU executes a fixed, quantized 2 × 2 stride-2 convolution. Its six channels encode horizontal chroma differences on both rows and vertical differences of their means. RGA makes a hardware copy from scatter-gather capture to a contiguous RGB DMA-BUF. The worker imports offsets into this buffer using rknn_create_mem_from_fd and binds each band with rknn_set_io_mem. CPU work includes exporting NCHW INT8 to a shared memfd, rescaling, rearranging and checking tiles. The transform approximates NEON rounding. Only the primary video path skips this extra copy.

## Reproducing the experiment

1. In a scratch directory with NumPy, ONNX and Linux RKNN Toolkit2 2.5.0, run `python3 "$LAB/model.py" 480`. This creates synthetic calibration arrays and `delta-480.rknn`. LAB points at this directory. The tested frame uses three bands. The 240-row variant passed the synthetic check but took longer.
2. Set ZIG, MPP_SRC and RM10_LIB as for the parent build. RKNN_SDK must contain rknn_api.h and librknnrt.so. RGA_SDK supplies im2d.h and related headers. From a clean scratch directory run `bash "$LAB/build.sh"`. The build creates three arm64 senders, chroma-npu and fixture. On the Mac, `bash "$LAB/../check.sh"` checks capture ownership and exact RGB matching along with the existing offline tests.
3. In an approved RAM-only test session on a free RM10, use a fresh root-owned directory `/run/rm10-chroma14` (0711) with an empty private subdirectory. Stage verified root-owned copies of isolate.py, chroma-npu, librknnrt.so, librga.so, delta-480.rknn and fixture. Use 0755 for executables and 0644 for model and libraries. Start `python3 -IB /run/rm10-chroma14/isolate.py 480` under a temporary service. The launcher uses a private mount namespace for the RGA, NPU and contiguous heap nodes, then drops to kvmd. The worker checks the socket peer UID and runs one job at a time.
4. Run fixture as kvmd first. It uses synthetic DMA-BUFs without opening the camera. Require exit 0. The experiment on this board saw maximum absolute residual error 2 and exactly one dirty tile after changing one byte at the last pixel. A separate direct native output probe rejected shape [1, 2, 240, 1152, 16]. The tested worker uses rknn_outputs_get.
5. Use the existing supervised wide RGB session with its rollback timer, replacing only the temporary sender-wide executable and rebuilding the temporary manifest. The sender requires the session444 lease and six buffers. For 01210 the worker is unnecessary. For 013130 and 145541 the worker must be available. Request 60 fps and 60 Mbit/s in the paired Prizma measurement client with the private render target. Allow 62, 74 and 74 seconds respectively. End each session before 6,000 processed frames. These binaries are bounded probes and must never replace a permanent sender.
6. Save only numerical sender lines starting with c14 or async14 in NAME.board, client timing events in NAME.metal and the output of sampler.py in NAME.cpu. Run the sampler on the board at lease acquisition. Use `python3 "$LAB/analyze.py" NAME.board` for per-phase and pooled statistics. The script trims each phase to [1.5, 11.5) seconds using independent local clocks. Latency arrays give p50, p95 and p99 in milliseconds. The camera timestamp, sender completion and client GPU completion are separate boundaries. A GPU completion does not indicate physical scanout.
7. Stop the temporary worker and remove the staged files and socket once the RGB supervisor has restored DVBM. Verify the signal, profile, pairings and USB and check that the DMA heap has been released.

## Result

At 2304 × 1440 on 2026-12-16, per-frame RKNN reached 12.35 sender FPS and 2.40 GPU FPS. 198 of 247 sender completions exceeded the local server's 100 ms age limit. Background NEON and RKNN reached 58.30 and 58.35 GPU FPS. The corresponding median preparation times before auxiliary HEVC were 35.63 and 117.46 ms. Background NEON reduced mean CPU use from 69.31% to 53.28% in the same session. Favor background NEON for the next long-run test. The effect of pinning on real scrolling and long sessions needs a separate check.

## Wide NEON sender with bounded overrun handling

Run `bash "$LAB/build-async.sh"` from a scratch directory with ZIG, MPP_SRC and RM10_LIB set. It builds `sender-wide-async` for the supervised wide RGB session. This target has no NPU dependency, phase switching or finite measurement buffer. Keep the existing service's single-viewer lease, thermal and CSI checks and its automatic DVBM restoration. The standard build and board configuration do not select this experimental sender.

The capture thread now owns DMA-BUF read synchronization. Start CPU access after dequeue and close it before requeue, after both MPP readers and the tile comparison release the slot. Shutdown joins the pump and the detail worker before ending any remaining accesses. The background worker writes the residual directly to the secondary MPP input between buffer sync calls. The existing staged submission path skips its memcpy when given the same mapped pointer. The primary encoder still imports the original packed RGB frame.

Three comparison workers partition whole tile rows and the consumer submits the main MPP job itself, avoiding a per-frame handoff. The one-channel pool has eight RGB slots, two more than the previous six. That costs roughly 19 MiB. The queue can preserve a previous completion when the next sequential frame arrives within 20 ms. It drains the older picture first, never waits for a second picture, and retires the oldest on overflow. The held and pinned slots never enter the release mask until all readers finish. All tile matches remain byte-exact. The normal sender keeps its six buffers and latest-only policy.

| Probe | Purpose |
|---|---|
| 6776 | Capture-thread synchronization, then compare using a dictionary of solid 64-pixel horizontal segments. Six buffers. |
| 8998 | Direct residual writes to MPP, then inline primary submission with three comparison workers. Six buffers. |
| 9 | Continuous inline submission with eight buffers and a single additional pending completion. |

The dictionary requires a full byte comparison before promotion and falls back to the original RGB bytes on collisions. It covered only 3.865% of segments on this source and is disabled in the final sender. No approximation, rolling hash or stale color mask is used to reach the frame rate.

For the bounded probes use the same paired Prizma measurement path, 50 seconds for each four-phase test and 88 seconds for probe 9. From the numerical trace directory run the following commands.

```sh
python3 "$LAB/analyze.py" 6776.board
python3 "$LAB/analyze.py" 8998.board
python3 "$LAB/analyze.py" --continuous 9.board
```

The continuous run takes its frame rate from timestamps on consecutive V4L2 completions and the Mac's independent GPU timeline. Use the full sequence counter to distinguish real omissions from rounding at the edges of a timed interval. The process lifetime includes initialization and teardown and is longer than the active stream. Check CPU and GPU gaps separately. A high average frame rate does not imply uniform presentation.

### Live validation on 2026-12-16

On the low-motion 2304 × 1440 HDMI source (59.944 Hz), probe 9 completed 5,274 pictures over an 88-second session with no capture gaps or evictions. During the 85-second measurement interval, Prizma 0.13 finished 5,095 consecutive pictures on Metal at 59.945 FPS. At least one tile had extra chroma in 5,032 of these pictures. Median and p95 V4L2-to-local-Moonlight times were 32.88 and 40.39 ms. Mean CPU use was 53.81%. The previous background NEON run on a different live interval gave 58.30 GPU FPS, 36.84 and 48.10 ms, and 53.28% CPU use. These times exclude the network and scanout. The observed HEVC rate was 1.87 Mbit/s with a 60 Mbit/s VBR target. Repeat with sustained motion before generalizing.

One standalone sender session ended unexpectedly after 2,441 pictures. The cause was not logged. The sender now records capture termination reasons and counts a final sequence violation before returning. The diagnostic repeat completed 5,270 pictures with zero evictions or gaps and ended after client disconnect. Over 85 seconds all 5,096 client frame IDs reached decoder readiness, with 4,992 GPU completions. A 1.018 s Metal gap coincided with a Mac display sleep/wake event. Five of twelve bridge attempts across both windows reached a stream. In one failed start the wide LT6911C profile initially matched, then register 0xB041 changed from 0x33 to 0x23 within 974 ms. A later attempt already read 0x23 at the first check. Retain full profile validation and the DVBM fallback. These results do not establish long-run stability.
