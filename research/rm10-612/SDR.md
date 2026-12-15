# RM10 SDR checks

The default build keeps its existing HEVC signalling. Compile the lab variant with
`-DVE_HEVC_FULL_RANGE=1` only when testing an 8-bit full-range NV12 input.
This selects MPP `prep:range` for HEVC. It adds no pixel processing step.

## Synthetic bench

Build `range-fixture.c` twice against the same board MPP headers and libraries
as `picture-probe.c`. Define `VE_HEVC_FULL_RANGE=1` for the second binary only.
Generate the 144-byte input offline.

```sh
python3 -B range_fixture.py > inputs
```

With the hardware encoder idle and the capture lock held, run each binary
as an unprivileged video user on the RM10. Feed the same input to each.
The binaries do not open camera handles. The two outputs each contain two
length-prefixed HEVC IDRs, all from artificial NV12 fields. The first uses
limited-range BT.709 patches and the second uses full-range BT.709 patches.
Run the verifier on a host with ffprobe.

```sh
python3 -B range_fixture.py default.out flagged.out
```

The verifier checks the advertised range and the hash of each HEVC slice.
A signalling change alone can change how clients display identical bytes.
Matching hashes on flat patches do not establish lossless video encoding.

## HDMI

Generate a static page with no script or fullscreen overlay on the test Mac.

```sh
python3 -B ../../src/moonlight/test/color_chart.py --plain > RM10-24.html
```

Open it on the actual HDMI source in SDR, fill the screen and move the cursor
to the edge. Opening inside a virtual desktop includes its color conversions.
The calibrated geometry is 2304 × 1440. Avoid changing the HDMI mode during
a session. This tests digital YCbCr values at two points. The physical display
and the color transforms after decoding are outside the test.

* Before encoding, `isp-chart.c` uses the existing RC2 ISP main path with
  exclusive ownership. Use the same non-root child configuration as the ISP
  probe and pass the main path returned by `session.exclusive()`. Keep the
  lock for the lifetime of the child and close all viewers first. It reads
  32 × 32 centers three times from the rolling buffer. It only emits 72 bytes
  of averages after the gray and primary signatures and stability checks pass.
  A moving scene is unsuitable. Never publish the DMA buffer itself.
* After decoding, use the paired Mac probe with `live --mac 2304 --color-chart`
  as documented in the [Moonlight test guide](../../src/moonlight/README.md).
  Compare both samples with `color_chart.identify`. A rejected chart, including
  a clipped or overlaid window, must leave all color settings unchanged.
* Compare latency at the same geometry and HEVC target using `native_stats.py`.
  The Mac endpoint is the VideoToolbox callback. It excludes display refresh
  and VDI processing before HDMI. Compare multiple trials and inspect the
  clock calibration before attributing small differences to the encoder.
