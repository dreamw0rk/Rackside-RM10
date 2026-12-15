# HEVC desktop color experiment

This option is for the 2304 × 1440, two-slice, 60,000 kbit/s RM10 DVBM path.
The firmware default stays unchanged. Set `RM10_HEVC_TEXT=1` when building
`picture-probe` or `text-fixture` using `build-line-probe.sh`. Both pass
`VE_HEVC_TEXT=1` to the NV12 adapter. MPP receives a chroma QP offset of
−9 for each channel. Luma QP, the deblocking filter, range and chroma
sampling remain unchanged. A different negotiated target uses normal settings.

## Synthetic comparison

Build from this directory with the same MPP headers and target libraries as
the live probe. Use a private workspace for test output.

```sh
RM10_PROBE=text-fixture sh build-line-probe.sh stock
RM10_PROBE=text-fixture RM10_HEVC_TEXT=1 sh build-line-probe.sh text
RM10_PROBE=picture-probe RM10_HEVC_TEXT=1 sh build-line-probe.sh picture-text
```

Prepare the synthetic input on the Mac with NumPy, Pillow and Arial.
The existing Moonlight panel routine uses BT.709 limited conversion.
The reference comes from iteration 370 of the earlier synthetic bitrate test.

```sh
PYTHONPATH=../../src/moonlight/test python3 - <<'PY'
from pathlib import Path
import numpy as np
import panel, rates
a = panel.make(Path("/System/Library/Fonts/Supplemental/Arial.ttf"))
v = np.frombuffer(a, dtype=np.uint8).reshape(1170, 1200)
Path("panel.nv12").write_bytes(np.vstack(rates.ref(v, 370)).tobytes())
PY
```

The tested panel SHA-256 was
`40cd958c1cd247e389d3ac17c270b4caebd1cdbd80cd07860e01eef072fb16b1`.
Run the two test binaries separately, as the unprivileged video user with
the hardware encoder idle and the exclusive capture lock held. Redirect
`panel.nv12` to stdin. Save stdout to `stock.bin` and `text.bin` respectively.
Only artificial HEVC frames are emitted. No HDMI input is requested by these
binaries. Score the two records on the Mac with the same panel file in the
working directory, FFmpeg including the trace_headers filter, and NumPy.

```sh
python3 text_score.py stock.bin text.bin
```

The synthetic panel moves for 90 frames and holds the final position for
30 frames. Measurements use the first 90 and last 20 frames. The mask
selects UV pairs with either absolute deviation from 128 above 22 in
columns 448–743. It is defined entirely by the pre-encode reference.
Each error array lists RMS luma and pooled chroma errors on the mask,
then on the whole crop. Size includes the full encoded picture. Elapsed
time in this benchmark includes a copy of the generated image and differs
from hardware HDMI capture.

## Frame stalls

On paired live tests, use the timestamp-enabled Moonlight client and
the RC2 numeric session traces. Collect `LABEL.socket`, `LABEL.tail`,
`LABEL.dat` and `build/LABEL-0-live.client`. Run the following locally.

```sh
python3 stall_report.py TRIAL_DIRECTORY LABEL
```

The report joins frame identifiers and compares intervals within each clock.
The first two and last one seconds are excluded. Gaps above 40 ms include
the frame ID gap and the intervals between starts of frames, final UDP sends,
first packets stamped by macOS and decoder callbacks. A packet gap with a
normal sender interval localizes the stall to the path between the two
measurement points. Identifying an access point, radio or driver as the
cause requires additional measurements. Do not treat skipped IDs as evidence
that an unsampled frame did not cross the network.
