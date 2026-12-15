# One HEVC picture from two independent slices

Lab use only on the RM10 diagnostic boot. A single ordinary HEVC decoder accepts
the output. This does not implement hardware line flow control. DVBM was
unbound on the tested 6.1 and 6.12 systems. In the pinned 6.12 tree,
drivers/video/rockchip/dvbm/rockchip_dvbm.c sets UPDATE_LINE_CNT to zero.
Neither the direct CIF driver nor the VEPU511 userspace MPP path establishes
the required producer/consumer link. The online fields in vepu511_common.h
alone cannot guarantee coherent reads.

## Contract

* Use the RM10 image with the MAC, SLICE_IRQ, LT6911_GUARDS and CSI_LINE lab
  switches. The tested FIT SHA-256 was
  2e9c7da46e953d95c7be1e0fe8cffd55110713a402213f1a2c3fa48aca920daf.
  Check the actual image. Several builds share this release string.
* Only NV12 at 2304×1440 and 59.94 Hz is accepted. The early path sets a
  dummy sink, stream 0 low_latency and wait_line 576. The line interrupt
  permits a private snapshot of 448 luma and 224 chroma rows. The fence
  gives the final DMA timestamp. Neither MPP nor RGA gets the in-progress slot.
  The post-fence CPU comparison includes both planes. Any stale sentinel or
  mismatch aborts the test. The lower encoder imports a completed slot with
  source_y 448 and vertical stride 1440. It holds ownership until join.
* Each encoder emits an independent IDR_W_RADL slice. The strict adapter matches
  both sets of parameter bytes against locally generated synthetic fixtures.
  A full-frame VPS/SPS/PPS replaces the regional sets. The lower slice starts
  at CTB 1008 (72×14) using a 12-bit address for the 72×45 CTB picture.
  Rewrite the slice header and byte alignment, keeping CABAC intact. Filtering
  across slices, dependent segments, tiles and WPP are off. Reject unsupported
  NALs and headers. This is a narrow adapter for trusted MPP output, not a
  general HEVC parser. Predicted regional streams can diverge along the seam
  because of motion-compensated references. Never join them with this adapter.
* The top and bottom use separate VBR controllers sharing 60 Mbps in proportion
  to height. Quality can differ at the boundary. Reusing an IDR slice requires
  exact NV12 equality. Each 60th capture forces refresh. The quiet mode keeps
  at most 250 ms between nominal sends on a static source, subject to frame
  granularity. This is experimental. It has no guarantee of motion quality.
* A 13-byte little-endian source header carries AU length, CIF SOF in µs and
  native geometry + key flag. All modes wait for a verified full AU before
  network transmission. No SSH video relay, preview, audio capture, HID test or
  firmware update is part of the probes. The authenticated lab server still
  supplies its normal silent audio. No pixel data is written to timing files.

## Lab variants

| Mode | Behavior |
|---|---|
| 0 | Normal full-frame DMA-BUF, GOP 60 |
| 1 | Full-frame DMA-BUF, all IDR |
| 2 | Two IDR slices, both after capture |
| 3 | Early top, serial validation, joined AU |
| 4 / 5 | Imported cacheable upper staging and writev, early / late |
| 6 | Single cacheable MPP input reused for the top |
| 7 / 8 | Exact top and bottom reuse with every AU / duplicate suppression |
| 9 | Reuse upper slice only with the cached input |
| 10 | Overlap upper verification with lower encoding, writev, no reuse |
| 11 | Same overlap plus exact upper reuse |

Modes 10 and 11 deliberately use a private CPU snapshot on misses. On the
board this was faster than validating a DRM mapping or reimporting it per frame.
A semaphore blocks publication until validation finishes. The bottom slot is
never requeued while hardware is reading it. Mode 11 avoids both the snapshot
and the top encode on a hit. The lower slot is never copied into MPP staging.
writev and splice avoid a joined-AU allocation and a Python payload copy.
The server and MPP still own output buffers, so this is not end-to-end zero copy.

## Build and validate

Use the ordinary MPP_SRC, RM10_LIB and ZIG environment from README.md.
Run the following in this directory with a separate scratch path in LAB.
Use an empty directory and keep credentials outside the repository.

~~~sh
cc -std=c11 -Wall -Wextra -Werror test-idr-pair.c -o "$LAB/test-idr"
"$LAB/test-idr"
python3 -B -m unittest discover
RM10_PROBE=picture-fixture sh build-line-probe.sh "$LAB/picture-fixture"
RM10_PROBE=picture-probe sh build-line-probe.sh "$LAB/picture"
~~~

The fixture needs idle MPP and the unprivileged kvmd account with video group
access. It never opens the camera. Capture only its synthetic stdout to
a binary file and run python3 check_picture.py on that file with FFmpeg
installed. This checks five offset imports and 20 full NV12 reconstructions.
Compare against separate hardware slice decodes, not the pre-encode pixels.

## Isolated trial procedure

Use the one-shot lab boot and verified rollback described in README.md.
This test needs an idle capture device and a dedicated, paired, encrypted
single-viewer Moonlight lab server in RAM. Keep the normal service untouched.
Use the ARMv8 live binary and the existing Mac test/run.py client. Do not
enable the synthetic recording flag with an HDMI source.

1. After pairing, stop the lab demand service, kvmd and kvmd-media. Leave
   lt86102d and the lab Moonlight server running. Use a root-owned
   /run/rm10-line directory with mode 0755. Install picture, line_lab.py
   and picture_lab.py there. Create its au FIFO as root with group kvmd and
   mode 0640. Replace only the temporary /run/rm10-moonlight/source.py
   with picture_source.py. Create state/live-timing. No hdmi.lease or
   previous live.socket should exist.
2. Start picture_clock.py HOST --identity KEY --known-hosts PINNED on the
   measuring Mac, redirecting stdout to clock.txt. It uses the same flags
   as the measurement client. Use one clock file per boot.
3. Start python3 -B picture_lab.py MODE 780 as root from the lab directory,
   redirect numeric stdout to NAME.rows and keep stderr separate. It starts
   the recorder as kvmd, waits up to 20 s for the authenticated reader,
   bounds the capture and restores all three knobs on exit. Start the
   paired Mac test/run.py with HOST live --mac 2304 --mbps 60 --seconds 10
   --label NAME --identity KEY --known-hosts PINNED. Capture its combined
   diagnostic output in NAME.log. The server spawns the source on connect.
4. After the client and recorder exit, move the lab state's live.socket
   into the Mac measurement directory as NAME.socket. Verify the controls
   are back to zero and MPP is idle between runs. After the last clock
   sample touch stop-clock. Restore the normal boot, services, HDMI and
   pairing state. Never leave the experimental source installed.
5. Run python3 picture_stats.py LAB NAME ... to correlate CIF SOF, the socket
   trace and build/NAME-0-live.client by exact timestamps and frame numbers.
   It rejects incomplete or misaligned runs. Use the fixed SOF interval
   [1.5, 8.5) seconds for every run. Delay arrays give median, p95 and max.
   Packet rates count HEVC access-unit bytes before encryption and FEC.
   A client callback marks decoded output, not presentation. Clock alignment
   uses 24 SSH round trips per sample with the five quickest midpoints.
   The server's elapsed socket trace is taken after the batch send call.
