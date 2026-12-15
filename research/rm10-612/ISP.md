# RM10 physical ISP input test on Linux 6.12

This is an opt-in, single-channel lab build for progressive 2304×1440 UYVY HDMI.
Use the temporary boot and recovery procedure in this directory. Keep the
production boot intact. The diagnostic kernel supports one ISP instance.
Do not use these overrides on a multi-camera system.

## Build

Use the pinned Rockchip tree and the same ARM64 build environment as
[the single-picture experiments](PICTURE.md). Set RM10_LAB_MAC,
RM10_LAB_SLICE_IRQ, RM10_LAB_LT6911_GUARDS, RM10_LAB_CSI_LINE,
RM10_LAB_DVBM, RM10_LAB_ONLINE and RM10_LAB_ISP to 1. The last option
applies isp.patch after the online patch. The build verifies the input
and output digests. Rebuild the Mac measurement client with
src/moonlight/test/build-probe.sh. It requires hardware HEVC and checks
the VideoToolbox hardware property on every decoder creation.

Build the three probes with ZIG, MPP_SRC and RM10_LIB from the lab environment.

```sh
RM10_PROBE=isp-source sh build-line-probe.sh isp-source
RM10_PROBE=online-probe sh build-line-probe.sh synth
RM10_PROBE=picture-probe sh build-line-probe.sh picture
```

Use root-owned executables and the corresponding line_lab.py, picture_lab.py,
isp_lab.py, isp_stats.py and ids_stats.py in /run/rm10-line on the isolated
trial system. The camera and
encoder run as kvmd. Stop competing camera users before the following tests.
No lab programs install services, flash the device or change the HDMI mode.

## Physical input

The board description enables only the CIF to ISP link, ISP, its MMU and
virtual channel 0. The register shadows are allocated before publication
and removed on teardown or failed probe. The earlier resume panic did not recur.
A separate stream-on panic at rkcif_csi_stream_start+0x198 was a NULL
cif_fmt_out. The CIF format lookup fell through to Bayer, and SDITF
ignored the failure. The patch maps UYVY and propagates setup errors.

On this board the 8-bit ISP acquisition port expects 4608 samples per
2304-pixel UYVY line. The default ingress stopped accepting crops above
1152 pixels. Setting rm10_wire to 2 preserves the CSI YUV422 data type
and parses the payload as bytes, with both hardware line widths in bytes.
This applies only to the online, non-HDR, non-DDR CIF path. The mainpath
writes a full NV12 frame, 4,976,640 bytes. No software color conversion.

```sh
cd /run/rm10-line
python3 -B isp_lab.py idle
echo 2 > /sys/module/video_rkcif/parameters/rm10_wire
python3 -B isp_lab.py source
python3 -B isp_lab.py monitor
python3 -B isp_lab.py request
RM10_PHASE_US=12800 python3 -B isp_lab.py marker > sweep-a.txt
RM10_PHASE_US=13200 python3 -B isp_lab.py marker > sweep-b.txt
python3 -B isp_lab.py wrapid > zero.txt
```

The default rm10_packed must stay disabled. The other wire values are
diagnostic only. Each measurement uses SET_WRAP before S_FMT, checks the
full frame length via the owner's DMA-BUF export, and checks the active
mainpath address against that allocation at every frame end. The source-only probes above neither map nor submit this buffer to MPP.
Only numerical counters are returned.

## Check the actual read boundary

Run locally on the saved numeric logs.

```sh
python3 -B isp_stats.py sweep-a.txt sweep-b.txt zero.txt
```

Path 5 leaves the encoder controls alone. Path 1 uses the native ISP
input without a software watermark. Variant 0 connects the ISP, 1 connects
both sides, and 2 and 3 also request frame information using each source
address selector. The source and windows belong to a private synthetic
encoder buffer. The real ISP drives the hardware counters only.

The test compares independently initialized deterministic HEVC jobs.
The second input has incorrect data at Y rows 768–831 and UV rows 384–447.
It is repaired at an observed line count, followed by DMA synchronization
and another hardware counter read. A repair completed at or beyond line
768 is inconclusive and rejected by the scorer. Each early control must
match. The two later trigger points are 608 and 640. A mismatch before the
source reaches those rows disproves safe consumption for the tested setup.
The wrapid check additionally requires frame counter zero at repair time.
Retry a missed window. The result can never authorize early live reads.

On this RM10 both late sweeps failed, including both VINF variants.
All ten early controls matched. The two frame-ID-zero checks also failed.
These original modes remain unqualified for live reads.

## Completed buffers through Moonlight

Run the usual native timing harness for mode 14 separately with
RM10_LAB_SOURCE=isp and with the variable unset. In both cases a
completed NV12 buffer goes directly from VIDIOC_EXPBUF to MPP without
a CPU mapping. The two HEVC partitions are produced by one hardware job.
Mode 14 never uses the diagnostic wrap allocation. Restore the wire
setting to 0 after stopping the streams, before leaving the trial.

For replay keep the ISP and CIF labels in separate native_stats.py calls.
Use ispa14 and ispb14 for the ISP refresh pair, cifa14 and cifb14 for
CIF. Use ispc14 and cifc14 separately for normal encoding. The code
groups captures by codec profile, so combining sources would pool them.
The timestamp runs from each driver's frame-start event to the Mac
VideoToolbox callback. Network clock error and differences in the two
interrupt positions limit sub-millisecond comparisons. The measurement
excludes display refresh, HID and any upstream VDI delays.

## Physical frame and source matching

Set RM10_LAB_IDS=1 in addition to the lab flags above. This applies
ids.patch to the pinned ISP build. Keep rm10_wire at 2 and rm10_packed
disabled for qualification and for both ISP profiles. Use a fresh
root-owned lab directory on each trial boot. Record the following as root.
Keep the files on the same boot and stop if either command fails.

~~~sh
cd /run/rm10-line
umask 077
RM10_ID_START=68 RM10_ID_COUNT=1 python3 -B isp_lab.py ids >negative.test
python3 -B ids_stats.py negative.test
RM10_ID_START=27 RM10_ID_COUNT=1 python3 -B isp_lab.py ids >qualified.test
python3 -B ids_stats.py negative.test qualified.test
~~~

Both triplets use the same active ISP phase and a private encoder input.
In 68 the encoder is disconnected from the physical line source. Only
the early repair at 64 must match. In 27, both late repairs (608 and
640) must also match. Each trial in 27 needs at least 30 consumer line
transitions, a selected consumer line of at least 1280 and no observed
overrun. The scorer rejects missed repair windows, software release,
inconsistent samples and errors. Only a qualified result enables profile
23 in picture_lab.py. Retain rejected traces for diagnosis.

### RM10 frame-end samples

The counters are read sequentially. On this board an active frame can end
with ISP low word 0x7fff while VEPU still reports line 1438. RC2.4 accepts
that single sample only in variant 27 when the previous line is near the
end, the following ISP sample shows the next 8-bit frame ID and low word
0x8000, and the same VEPU slot confirms completion of the original frame
and source within 500 µs across all three reads. Both the buffer and source
words must have ended at the final read. The original marker, producer ID,
reference comparison, transition and overrun checks still run. Only active
lines through 1440 count toward progress. An unconfirmed end retains the
bounded recheck. Invalid sequences and encoder status errors still fail.

Run **python3 -B -m unittest test_ids_stats test_rc2** from this directory
to exercise the trace decoder, including ID wrap, conflicting frame IDs,
misaligned slots, gaps, deadlines and hardware errors.

The channel-0 tests saw no VPU progress. A channel-1 ISP-base experiment
triggered an IOMMU fault. The lab kernel and launcher exclude this path,
late attachment, and untested channels. The scorer can still replay old
logs. The selected setting requests and returns frame information on
channel 1 with both IDs checked. It selects the MPP-mapped source base
(DVBM_CFG 0x33). The driver checks the actual ISP frame and source against
the selected slot. The raw frame byte must match even on slot 3, where
the MPP C bitfield exposes only one bit. The register layout helper
checks the offsets and masks separately from the hardware experiment.

## Live hardware overlap

~~~sh
RM10_LAB_SOURCE=isp python3 -B picture_lab.py 23 360 verify >local.rows
# Start one at a time with the authenticated native measurement client
RM10_LAB_SOURCE=isp python3 -B picture_lab.py 23 840 refresh >ispa23.rows
RM10_LAB_SOURCE=isp python3 -B picture_lab.py 14 840 refresh >ispa14.rows
~~~

Use the same 11-second Moonlight harness as for mode 14. Omit refresh
for normal HDMI. Refresh forces intra coding of the first 704 rows at
QP 18 without modifying HDMI, HID or the remote desktop. Mode 23 imports
one owner-exported full-height NV12 DMA-BUF into one two-slice HEVC job.
No CPU mapping, software watermark, software ACK or band merge is used.
C and Rust still handle the compressed bitstream. This is a bounded
laboratory session. Stop the streams before restoring rm10_wire to 0.

Variant 69 retains the connection across frames. The driver polls only
before start, normally accepting lines 16–512, with a final readback
bound of 544 and a 6.5 ms SOF age limit. It uses the dedicated DVBM clear
while disconnected on a fresh attachment. An invalid source never
receives a start command. Variant 70 reconnects on each job and waits for
a new frame, which can halve the frame rate. Neither mode feeds synthetic
lines to the running hardware. A failed job invalidates the trial.

The h record contains the ISP sequence, frame byte, launch line, ENC_ID,
final ISP and control words, slot, first slice IRQ time and two raw words.
The last word contains simultaneous producer and consumer line counts.
The w record carries the single hardware start and completion. The
t record uses that same start in both time fields for mode 23. There is
no DQBUF timestamp or software gate in this mode. The first UDP send may
still wait for the full result on IDRs and small slices. Replaying the
following on the Mac needs clock.txt, socket, tail and client records.

~~~sh
python3 -B native_stats.py . ispa23 ispa14 ispb14 ispb23 ispquietc23 ispquietc14
python3 -B native_stats.py . --seconds 25 isplong23
python3 -B native_stats.py . cifa14 cifquietc14
python3 -B ids_baseline.py /path/to/ISP-DVBM-timings.zip
python3 -B -m unittest discover
~~~

### RM10 validation

In a 2304×1440, 59.94 Hz run using 6.12.69, Wi-Fi with AWDL disabled
and a 60 Mbit/s HEVC target, two 8 s forced-refresh windows per mode
gave these pooled results. Each window started two seconds after capture
began. The Mac client required VideoToolbox hardware decoding.

| ISP mode | Decoded | First / final send p50, ms | Decode callback p50 / p95, ms |
|---|---:|---:|---:|
| Completed buffer (14) | 960 | 25.10 / 30.08 | 33.58 / 36.82 |
| Physical overlap (23) | 960 | 10.55 / 17.73 | 21.08 / 24.97 |

The first batch preceded frame end for 944 of 960 pictures in mode 23.
A separate 25 s window delivered all 1,499 frames at 59.944 FPS, with
a median of 21.15 ms. At the first slice IRQ the median source line was
774 and the median consumer line was 735. This samples one point per
picture. The test cannot establish pixel equivalence on arbitrary live
input or long-term stability. One mode 23 callback took 89.87 ms, of
which 70.15 ms elapsed between the final send and client submission.

The first ring trial exposed a persistent late-frame flag. The ordinary
MPP reset did not clear it. The final build uses the dedicated disconnected
DVBM clear above and retains status checks. The final test did not inject
a new fault to validate recovery from arbitrary errors.

### Late DVBM counter on live HDMI after RC2.4

The [Rockchip register layout](https://github.com/rockchip-linux/mpp/blob/9b56348cc61393c84662e6d6dd78feae67773a36/mpp/hal/rkenc/common/vepu511_common.h#L1157-L1182)
calls ST_ENC at 0x4020 bit 20 dvbm_fcnt_late. A success IRQ by itself
does not qualify a frame. Keep the final error mask and the existing
session fallback. The flag alone does not identify which event arrived
late or whether an output picture would be visibly damaged.

On one RC2.4 board, with 2304x1440p at about 59.94 Hz, delaying submission
until 32.481 ms after the previous accepted SOF reproduced the isolated
flag on job 11. ISP sequence advanced from 3307 to 3309. The encoder
launched on line 22 in slot 3, with CTRL 0x133 at selection, one hardware
start and IRQ 0x09. The masked final error was 0x00100000. Two other
trials near a frame boundary hit source rejection and an MPP timeout.
Count these separately. Neither timeout proves a final ST_ENC value.

The first guard (1f39f4d) checked the *age at submission* using CLOCK_MONOTONIC.
Use only the qualified 59.90–60.00 Hz timing. Rebase on every accepted
SOF. Below 21.5 ms the normal path submits immediately. For late jobs
up to 250 ms, aim for 8.5–13 ms into a scan. This leaves room beyond
line 512 and before blanking for mode 69 to disconnect, clear and wait
for a fresh frame. Use mode 70 for one job if outside the prediction
horizon, interrupted or still outside the target on wakeup. The driver
retains all source, slot and launch checks. Scheduling delays between
this check and the hardware launch remain possible.

Hold the first picture and each post-gap picture through RM10_END.
Successful pictures then use the existing whole-frame path. Consecutive
pictures remain eligible for early HEVC prefixes. No change to DMA
buffer ownership, bitstream encoding, client or recovery policy.

The instrumented local verification used real HDMI, pinned DMA, a local
bitstream sink and counters only. No viewer, network or adaptive side
stream was involved. Across 13 runs the guarded build completed 4740
jobs with 216 injected pauses, no hardware errors, no timeouts and zero
early prefixes on 222 post-gap pictures. The two unpaused runs delivered
1500 consecutive frames at 59.945 fps. When targeting 32.4 ms in 30
repetitions the median SOF interval was 50.03 ms. This spends a further
source period to resynchronize. These results do not establish a field
failure rate or measure end-to-end latency. The installed RC2.4 image
does not contain the guard.

Run the portable timing and prefix tests from this directory.

~~~sh
cc -std=c11 -Wall -Wextra -Werror test-isp-phase.c -o /tmp/test-isp-phase
/tmp/test-isp-phase
~~~

### Offline layout check

The original archive contains isolated snapshots without ENC_ID readback
or VSP positions. To check the bitfield layout independently, compile
ids-layout.c on Linux ARM64 using [the pinned MPP tree](https://github.com/rockchip-linux/mpp/blob/9b56348cc61393c84662e6d6dd78feae67773a36/mpp/hal/rkenc/common/vepu511_common.h).

~~~sh
lab=$PWD
cd "$MPP_SRC"
mapfile -t dirs < <(find . -name '*.h' -printf '-I%h\n' | sort -u)
gcc -O2 -Wall -Wextra -std=gnu11 "${dirs[@]}" "$lab/ids-layout.c" -o /tmp/ids-layout
/tmp/ids-layout
~~~

The layout check covers ST_ENC bit 20, 256 frame IDs, two source IDs and 64 configurations.
It does not establish how the silicon uses them.

### Forced disconnection after an overdue submission

A subsequent uncached NPU trial crossed sequence 14675 to 14677 and
reported bit 20 despite the phase heuristic. Profile 23 now requests
mode 70 for **every** job at least 21.5 ms late relative to the previous
accepted SOF. Waiting until midscan is only a hint. Never forward an
unverified prefix after a discontinuity. Keep the existing fault exit.

Two local campaigns on the installed kernel covered 6660 submissions in
28 runs with 284 injected gaps. All injected jobs used 70 and none
released a prefix or reported bit 20. The 285 mode-70 jobs, including
one natural delay, were each followed by a skipped source picture.
This tradeoff motivates a driver-side counter check. The optional
RM10_LAB_ISP_RETAIN kernel patch was built separately and was **not**
used for these runs. See [GRID.md](npu-roi/GRID.md) for the lab setup.
