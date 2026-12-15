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

Use root-owned executables and the corresponding line_lab.py, picture_lab.py
and isp_lab.py in /run/rm10-line on the isolated trial system. The camera and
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
mainpath address against that allocation at every frame end. No live
buffer is mapped by these probes or submitted to the encoder in wrap mode.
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
The ISP signal reaches VEPU511, but gating remains unqualified.

## Completed buffers through Moonlight

Run the usual native timing harness for mode 14 separately with
RM10_LAB_SOURCE=isp and with the variable unset. In both cases a
completed NV12 buffer goes directly from VIDIOC_EXPBUF to MPP without
a CPU mapping. The two HEVC partitions are produced by one hardware job.
The live path never uses the diagnostic wrap allocation. Restore the wire
setting to 0 after stopping the streams, before leaving the trial.

For replay keep the ISP and CIF labels in separate native_stats.py calls.
Use ispa14 and ispb14 for the ISP refresh pair, cifa14 and cifb14 for
CIF. Use ispc14 and cifc14 separately for normal encoding. The code
groups captures by codec profile, so combining sources would pool them.
The timestamp runs from each driver's frame-start event to the Mac
VideoToolbox callback. Network clock error and differences in the two
interrupt positions limit sub-millisecond comparisons. The measurement
excludes display refresh, HID and any upstream VDI delays.
