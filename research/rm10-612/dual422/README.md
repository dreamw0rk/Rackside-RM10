# RM10 dual HEVC 4:2:2 experiment

The [adaptive HDMI experiment](ADAPTIVE.md) extends this synthetic bench.

The original bench takes a synthetic NV16 desktop at 2304 × 1440. It runs two HEVC
Main encoders through MPP on the RM10 and requires two hardware VideoToolbox
decoders on Apple Silicon. The Mac combines their decoded planes with NEON.
The receiver is a standalone measurement client. The synthetic bench runs separately from HDMI capture and HID.

## Two representations of the same color

For each pair of Cb or Cr values from consecutive rows, the primary stream
uses the rounded-up average. The second stream carries the signed half
difference, rounded down and biased by 128. Their sum and difference recover
both rows with at most one code of rounding error before HEVC. Both encoders
are lossy. The source contains horizontal 4:2:2 subsampling throughout.

The main NV12 input uses the production 60 Mbit/s VBR text profile,
chroma QP offsets −9, GOP 60 and the 23+22 CTU split. The second NV12
input uses 2304 × 480, 20 Mbit/s VBR, GOP 60 and no slice split.
Its Y plane holds the first 480 rows of the residual with Cb and Cr
side by side. The remaining 240 rows fit in its interleaved UV plane.
The dual run adds a third as many coded pixels to the same primary stream.
Its total target is higher. Both streams must refer to the same frame.
The lab wire format groups complete access units by frame number and
uses reliable SSH. It waits for both before transmitting. It has no
Moonlight packetization, loss recovery, early slice delivery or display.

## Build and run

Use macOS on ARM64 with the Apple SDK, Zig, the matching Rockchip MPP
headers and target libraries. Set MPP_SRC, RM10_LIB and optionally ZIG as
for the other probes in this repository. Use Python 3.13 with NumPy
and Pillow. Work in a fresh, private directory. Start at the checkout root.

```sh
export LAB="$PWD/research/rm10-612/dual422"
export PYTHONPATH="$PWD/src/moonlight/test:$LAB"
cd "$(mktemp -d)"
sh "$LAB/build.sh"
python3 -B -m unittest test_dual
python3 -B - <<'PY'
from pathlib import Path
import panel
font = "/System/Library/Fonts/Supplemental/Arial.ttf"
Path("panel.nv16").write_bytes(panel.make(font, nv16=True))
PY
```

Stage sender, ring and panel.nv16 as root-owned files under /run/rm10-422
on an idle RM10 lab image with the 6.12 slice fixes. Give kvmd read access
to this directory and these files, plus execute permission for the binaries
and directory. Use the same trusted SSH identity and pinned host keys as for
the other lab probes. Set RM10_HOST, RM10_KEY and RM10_KNOWN_HOSTS locally.

```sh
sh "$LAB/series.sh"
```

The runner checks the capture lease, MPP sessions, wire mode, encoder lock
and temperature before each process. It drops to kvmd with the video group
and a 26-second limit. It will not interrupt an existing viewer. The device
requires an idle slot for the entire series. Remove the three staged files
afterwards. For an offline rerun, extract synthetic.tar.gz into a fresh
directory and run `python3 -B "$LAB/report.py"` there.

## Interpretation

* Mode 0 submits only the main track. Mode 1 submits main then auxiliary.
  Mode 2 submits on separate threads to the same hardware encoder.
* The sender path renders a text panel at a moving horizontal offset.
  It scrolls vertically by three rows per frame, then holds still. It copies
  luma and splits NV16 directly into the mapped MPP buffers. The ring path
  replays eight prefilled DMA buffers in a ping-pong loop. It isolates
  encoding and transmission from CPU rendering and packing.
* Streaming targets 60 FPS. Burst removes pacing and sends timestamps
  and sizes only. The reported producer FPS includes all time between
  successive completed jobs, including rendering in the sender path.
  Normalized Mbit/s multiplies mean HEVC bytes per frame by 480/1e6.
  The actual payload rate uses the measured producer FPS.
* Both ends use monotonic microseconds. Of 24 pings on each side of
  the trial, take the median offset of the five shortest round trips
  and interpolate. Asymmetry and Wi-Fi buffering can move the estimate.
  Ready time starts after rendering, immediately before packing or
  encoding for prefilled DMA. It ends after hardware decoding and
  chroma reconstruction. All Mac timestamps precede optional crop copies.
  Samples omit the first 60 frames of every run. Rates aggregate counts
  and elapsed time within runs, with no inter-run gaps.
* Quality uses the same 296 × 780 text strip from every third frame.
  Undo the vertical scroll before calculating RMSE against actual NV16.
  Select both components where either differs from 128 by more than 22.
  For single-stream input the scorer compares both row repetition and
  centred vertical interpolation. The 4:2:2 output has no vertical scaling.
  The viewer shows frames 81 and 165 and plots two independent DMA trials.
* Product integration would need access to the 4:2:2 data before ISP
  conversion, synchronization with DVBM, transport negotiation and a
  fallback to the primary stream when an enhancement frame arrives late.
