# RM10 asynchronous text ROI experiment

See [the tiled RGA experiment](GRID.md) for the opt-in DMA-BUF build.
The instructions below cover the original memfd build.

This opt-in experiment adds a server-side priority map to HEVC in the 2304×1440
ISP DVBM path with Adaptive 4:2:2 enabled. The production build does not set
`VE_NPU_ROI`. The Moonlight protocol and decoder stay unchanged.

The existing ISP selfpath worker downsamples NV16 luma 2×2 with NEON. It
offers one 1152×720 image at a time through a size-sealed memfd. No full-size
copy or NPU wait is added to the DVBM path. The NPU runs the quantized
convolutions. A CPU summed-area search picks up to eight nonoverlapping
32-pixel aligned rectangles, each at most 512×160. The main encoder uses
relative QP −6 via MPP KEY_ROI_DATA on subsequent frames. The detail encoder
is unchanged. There is no OCR or storage of HDMI images.

After a one-second live startup delay the side worker checks for changes
at most about ten times per second. An exact match of the entire reduced
input refreshes the map timestamp for up to one second after inference.
A map expires 220 ms after the last observation. IPC is nonblocking. A
missing broker, stalled worker, or invalid result leaves the base stream
running without priority regions after expiry. A broken connection stays
disabled until the next session. The synthetic fixture omits the startup delay.

## Build outside the checkout

Use an absolute path in ND pointing to this directory. Use the lab's matching
MPP source and target library directory (MPP_SRC and RM10_LIB), plus Zig.
The tested MPP revision is 9b56348cc61393c84662e6d6dd78feae67773a36.
RKNN_SDK is a flat directory with rknn_api.h and AArch64 librknnrt.so from
[Rockchip RKNN Toolkit2](https://github.com/airockchip/rknn-toolkit2/tree/2c723177a94fac65cbc036d722907ddbc91980cf/rknpu2/runtime/Linux/librknn_api).
The SDK binaries are not distributed here.

```sh
sh "$ND/build.sh"
cc -Wall -Wextra -Werror -O2 "$ND/test-tiles.c" -o test-tiles
./test-tiles
zig cc -target aarch64-linux-musl -O2 -Wall -Wextra -Werror "$ND/test-client.c" -o test-client
# Run ./test-client on Linux arm64 in a clean container without a broker.
```

Run train.py in an empty directory on macOS with Python, Pillow, NumPy, ONNX,
PyTorch 2.9.1 and the Supplemental fonts named in the script. This generates
text.onnx and twelve calibration files. Run convert.py in the same directory
with RKNN Toolkit2 2.5.0 on Linux x86-64 to produce text.rknn. Training and
validation use synthetic screens. The validation logits threshold differs
from the final region selection heuristic. Neither measures OCR accuracy.

## Volatile lab only

Keep a root-owned /run/rm10-roi directory (0755) with an empty private/
subdirectory, broker.py, roi-worker, text.rknn and librknnrt.so. The worker
loads its runtime from its own directory. The tested model SHA-256 is
`dbbf18fad4e94db30f82eb6a2942d5d78c02761a7ebe01230db79e9b2530a469`.
Start the broker once under a time-limited, isolated root service using
`python3 -I -B /run/rm10-roi/broker.py` with NoNewPrivileges and core dumps
disabled. Never use writable-by-client binaries or a shared temporary directory.
The launcher uses a private mount namespace to expose the NPU and alias the
two system heaps to the RK CMA device for the inference process, then drops
groups and switches to kvmd before accepting any clients. The tested board
has no active NPU IOMMU translation. Regular heap allocation timed out.
Do not change host device permissions or map the video service to this heap.

Use picture-roi in place of the picture probe only in a disposable service
namespace. Keep the installed session qualification, watchdog, HID, profile,
and fallback intact. Stop the transient services and remove the scratch
directory and socket after testing. An early uncached trial hit VEPU511 bit
20 across a sequence discontinuity. Two short cached runs passed. Extended
motion, restart and memory pressure tests are required before deployment.

## Reproduce the measurements

For the fixture, generate panel.nv16 using make(font_path, nv16=True) in
src/moonlight/test/panel.py. In an exclusive lab window with the live encoder
idle, run as the non-root video service account with its existing media access.
Only generated synthetic HEVC should be redirected to files.

```sh
./fixture 0 60000 <panel.nv16 >qbase.bin
./fixture -6 60000 <panel.nv16 >cached.bin
python3 -B "$ND/score.py" qbase.bin cached.bin
python3 -B "$ND/live_score.py" live
```

The quality scorer needs NumPy and FFmpeg. The synthetic fixture scores
luma and chroma separately, with a single residual after motion stops. Its
main_mbps field uses a nominal three seconds for 180 frames. approx_infer_ms
is a per-frame map field, including repeated values, not a timing sample
per inference. The live scorer reads only numeric traces gathered with the
existing [Enhanced measurement client](../dual422/enhanced). See its groups
table for exact labels. The archived qroi and npu trials predate the cache.
A live window starts 2 s after the first SOF and spans 20 s. G is Metal
completion on the Mac. Neither physical presentation nor input response is
measured. Compare the stock firmware and guard-only control separately.
