# One HEVC picture from two independent slices

Lab use only on the RM10 diagnostic boot. A single ordinary HEVC decoder accepts
the output. This does not implement hardware line flow control. The original IDR experiment
ran with DVBM unbound. The [GOP 60 experiment](#predicted-pictures) binds
rk_dvbm for a software event path. In the pinned 6.12 tree,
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
* In modes 1 through 11 the encoders emit independent IDR_W_RADL slices. The strict adapter matches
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
| 12 | Early, gated P slices, cached upper MPP input, GOP 60 |
| 13 | Same P slices and buffer strategy, both jobs after ordinary DQ |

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

## Predicted pictures

Set RM10_LAB_DVBM=1 with all four lab switches in the contract. This adds
dvbm.patch after csi-line.patch and compiles CONFIG_ROCKCHIP_DVBM=y.
The tested FIT SHA-256 was
6f7e7d2c7e84d26215314eed47c0849a5510063a7a6ead14604e3bdbcece6565.
The same release string also identifies builds without this change.
Check the actual digest, the rkdvbm driver link and /dev/rm10-dvbm.

The gate is software inside rk_dvbm. RKCIF records the slot and the unique
fence context and sequence at line 576, then marks frame end before signaling.
A privileged launcher opens one descriptor for the trusted probe. ARM binds
the permit to the submitting process and band. VEPU511 checks actual HEVC
picture dimensions against the pending permit at MPP job creation. DONE
requires a successful admission. A failed or stale fence, wrong index or
repeated permit aborts the run. A deliberately wrong slot must return ESTALE
before frame one. The lower permit also requires a successful signaled fence.
VBR retries can be part of one permit. The gate counts admissions, not encoder
starts. It cannot verify the identity of a DMA mapping or bound motion vectors.
Keep the trusted client, completion checks and buffer ownership rules intact.
The gate never programs VEPU online read limits. A single hardware job
consuming an incomplete buffer remains unverified.

The early path copies the top once into a reusable cacheable MPP buffer.
Validation waits for frame end and compares luma and chroma while the lower
encoder reads the completed DMA-BUF. The lower slot is held until the worker
returns. A semaphore gates publication. Both paths preserve GOP 60, advance
both reference chains, and use writev for one picture. They never reuse
a predicted slice across pictures. No payload is sent before validation.

inter-pair.h accepts the allowlisted IDR parameter sets followed by the
tested TRAIL_R syntax, a single previous reference and equal picture order
counts 1 through 59. The lower header gets a 12-bit address after PPS ID.
The independent CABAC payloads remain in their original buffers. MPP requests
intra coding on 160 rows either side of the seam. A regional decoder pads
reference samples at an edge where a full-picture decoder can see the other
slice. The ROI reduces that risk at a substantial bitrate cost. There is no
proof of a hard motion bound or equivalence on every possible scene.

### Synthetic reconstruction test

Build the standalone fixture on the host. Its input is generated in memory.
Run it as an unprivileged video user with idle MPP. No capture or KVM required.
Each invocation writes length-prefixed pairs to stdout. Transfer only these
synthetic fixtures to the measuring host. The host oracle requires FFmpeg.

```sh
RM10_PROBE=inter-fixture sh build-line-probe.sh "$LAB/inter-fixture"
cc -O3 -shared -fPIC inter-host.c -o "$LAB/inter.so"
cc -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined \
    test-inter-pair.c -o "$LAB/test-inter"
"$LAB/test-inter"
# On the encoder board in a private scratch directory
for scene in 0 1 2 3 4 5 6 7 8 9; do
    ./inter-fixture "$scene" 160 64 > "$scene-160-64.bin"
done
# On the host after transferring the generated files
python3 check_inter.py --library "$LAB/inter.so" "$LAB"/?-160-64.bin
```

Scene 0 is static. Scenes 1 to 3 scroll by 7, -13 and 42 rows. Scene 4
adds horizontal motion. Scene 5 moves a patterned window through the seam.
Scenes 6 to 9 shift by 161, -161, 192 and 239 rows. For negative controls,
repeat scene 6 with guard 0 or 96 and expect nonzero oracle status.
Compare against the two decoded references. This measures reconstruction
drift introduced by joining, independently of ordinary HEVC loss.

### HDMI scoring

Use the isolated trial procedure above with labels and modes in order
base1 0, post1 13, inter1 12, inter2 12, post2 13, base2 0.
Save the two rm10-dvbm release lines in journal.log. Run
`python3 inter_stats.py LAB` after the trial. Each mode pools two disjoint
seven-second windows. socket_to_client includes clock uncertainty and
Moonlight reassembly. client_to_decoder includes client buffer preparation.
A single extra admitted upper job is possible during pipe shutdown.
Mode 12 completed the top before frame end on 784 of 840 measured frames.
Pooled medians were 25.859 ms to encoder output and 34.096 ms to VideoToolbox,
versus 28.419 and 34.220 ms for mode 0. At 11.801 versus 0.615 Mbps on the
low-motion input, the measured tradeoff favors the existing full-frame path.

## Native Moonlight trials on 6.12

The native modes use the same geometry and restricted GOP as the paired
experiment. Use the one-shot image with dvbm.patch and the patched VEPU511
driver. The tested image digest is
`6f7e7d2c7e84d26215314eed47c0849a5510063a7a6ead14604e3bdbcece6565`.
The gate checks each actual submission against the RKCIF slot, fence and
line state. This is software coordination of two hardware jobs. There is
no autonomous line handshake between CIF and VEPU. The upper 448 rows
plus 224 chroma rows still need a 1,548,288-byte private snapshot.

| Mode | Encoder input | Output |
| --- | --- | --- |
| 14 | Full capture, MPP partition at CTU row 23 | Allow prefix |
| 15 | Early top, libc snapshot and comparison | Send joined picture |
| 16 | Same as 15 | Allow prefix |
| 17 | Early top, NEON snapshot and exact comparison | Allow prefix |
| 18 | Same band geometry and NEON as 17, both after DQ of the full frame | Allow prefix |
| 19 | Full capture, one MPP job, no partition | Send whole picture |
| 20 | Early top, NEON snapshot, libc comparison | Allow prefix |

Build with `RM10_PROBE=picture-probe ./build-line-probe.sh picture`.
Use the isolated, paired test server described above, with native direct
video and segmented UDP. Stop its demand worker and both kvmd services
in the lab. Keep the HDMI bridge and server active. Install line_lab.py,
picture_lab.py and the executable as root-owned files in /run/rm10-line.
In the server state directory enable the live-timing flag and ensure the
three timing files are absent before each client connects. No FIFO is needed.
Run `python3 -B picture_lab.py 17 840` and wait for the armed message
before starting the authenticated 11-second Mac probe. Use a 2304×1440
60 FPS client and 60 Mbps VBR. The optional final argument `refresh`
requests intra at QP 18 across the first 704 lines to exercise the transport
on quiet HDMI. It changes encoding decisions without changing the pixels.

The launcher checks ownership, trial boot, idle state, temperature and
mode. It restores capture controls when the child exits. Capture runs as
kvmd. C connects to the session-specific socket using the lease inode.
For early modes, wait_line 576 is required. A P prefix can leave only
after the frame fence, complete byte comparison, sentinel check and slice
header validation. The lower job reads the completed DMA buffer in parallel
with these checks. The upper bytes are omitted from the continuation.
IDR and small frames stay whole. The Rust packetizer chooses a legal RTP
boundary. Gaps, mismatches and unsupported headers abort the experiment.
The previous seam safety and restricted prediction limitations still apply.

### Replay

Store stdout as LABEL.rows, live.socket as LABEL.socket, and live.tail
as LABEL.tail (empty for no splits). Store Mac times under
build/LABEL-0-live.client. Use one chronological clock.txt for the boot.
Archive only numeric timings and the kernel gate reports in journal.log.
Use labels like a14 and c17 with the mode as the suffix. Pass all labels
in capture order to `python3 native_stats.py LAB a14 c17`. For each
session, the window runs from 2 s inclusive to 10 s exclusive relative
to the first SOF. Triples are median, p95 and maximum in milliseconds.
The udp field uses the last matching batch, including the continuation.
The mac field ends at VideoToolbox completion. Only this last stage needs
cross-device clock calibration. Do not combine refresh results from
different input scenes for an equal-load comparison.

Use `python3 -B -m unittest discover` here. Build test-line-neon.c for
AArch64 with assertions enabled. Test both the vector and scalar-tail
implementations of the existing Moonlight packet_cost example in separate
build directories. For the scalar reference, remove only the unsafe
16-byte loop in transport/rm10.rs, starting the fallback at zero. Keep
AES and PMULL enabled for both. With identical synthetic sizes, collect
scalar.cost and vector.cost in matching order for checksum and cost
comparison. Code inspection cannot measure SIMD pipeline utilization.

## Online consumer qualification and direct DMA on RV1126B

Build with the five flags RM10_LAB_MAC, RM10_LAB_SLICE_IRQ,
RM10_LAB_LT6911_GUARDS, RM10_LAB_CSI_LINE and RM10_LAB_DVBM set to 1
plus RM10_LAB_ONLINE=1. The additional patch is specific to that build.
The tested image had SHA-256
`20bff63652fa1abf93b80746f244cb1818d678271284343360d92154a9d124b6`.
Keep this out of the normal kernel. The capture node must be exclusively
owned by this lab process. The test changes the VEPU programming for
designated tasks and may trigger a timeout on different hardware.

**The current RM10 fails the hardware watermark test.** Do not submit a
full, incomplete HDMI frame. Mode 21 is a candidate for a hardware-paced
consumer using a software line notification. Its launcher requires two
successful delayed-producer tests before it will run. Even a successful
test would only qualify this consumer for further work. A direct physical
producer link would need its own evidence.

Use the previous isolated one-shot procedure. Build both `picture-probe`
and `online-probe` with build-line-probe.sh and install them in the test
directory as picture and synth alongside online_lab.py, picture_lab.py
and line_lab.py, all owned by root. Run the following separately with the
lab demand worker and both kvmd services stopped.

* `python3 -B online_lab.py passive` checks the fully written synthetic
  reference, buffer mapping and timing at the actual VEPU job.
* `python3 -B online_lab.py observe` runs two CIF streams with no output
  file while polling the VEPU511 DVBM counters on powered synthetic jobs.
  Five passive and five listening jobs produced no visible input line or
  frame activity. The observer samples only during those jobs.
* `python3 -B online_lab.py 0` runs an isolated negative test. Variants
  0–3 combine the two source base and ack selector choices from
  vepu511_common.h. The input is a private, valid DRM allocation. Two
  bands of Y and UV are deliberately different until the producer
  restores them and releases the line limit. The test checks the actual
  completion IRQ, release order and bitstream equality. On this board all
  four candidates finished at about 10.3 ms, before the first 17 ms
  release, with different output. This is a failed qualification. The
  22 ms test is intentionally skipped on failure. The held field records
  a requested gate, never proof of a hardware stall.
* `python3 -B picture_lab.py 22 180 verify` is an independent local check.
  Two sequential hardware jobs using the same slot and independent MPP
  histories must produce identical upper slices before and after FE.
  The first result can arrive after FE under load. The match trace reports
  whether the hardware started and finished early. Repeat for 900 frames.
* Mode 22 without verify streams to the native Moonlight test server.
  As in mode 17, select refresh only for the forced intra series.
  Keep one continuous Mac/board calibration for each scored interval.
  For replay, select only the corresponding kernel permit reports in
  launch order. The last frame at client disconnect can have an extra
  upper submission, so only scored complete frames enter latency metrics.

Mode 22 does not set DVBM online registers. The CIF line interrupt still
gates access to a 448-row crop at line 576. No CPU mapping of the capture
planes or NV12 staging buffer is used by this producer. An imported
DMA-BUF must match the vb2 export cookie, fence, index and MPP mapping.
The vertical stride remains 1440 so UV starts at 2304 × 1440. The VEPU
start marker precedes the hardware start write, and the finish marker
comes from the IRQ. Source ownership persists through the second job.
Only the completed slot can supply the lower 992 rows. The two bands
still require a restricted GOP and intra guards. Output packet handling
and this path's software coordination remain. The absence of a source
copy does not guarantee zero copies of encoded data or correct prediction
across every possible seam motion.
