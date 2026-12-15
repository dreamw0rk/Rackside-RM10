# Block Adaptive 4:2:2, RKNN and DVBM lab build

This is an optional hardware experiment for the 2304×1440 ISP profile. The
flag below builds a separate server, tests, and two **synthetic-only** replay
binaries. The normal server still uses the original whole-image extension.
Keep the replay programs outside the production image. They require the lab
measurement lease and do not read HDMI.

## Transport and lifetime

* The selfpath tracks 36×45 tiles of 64×32 pixels. Exact NV16 chroma changes
  invalidate the corresponding regions immediately, including a change and
  return to a previous value. A discontinuity over 100 ms resets eligibility.
* The wire still carries one independently decodable 2304×480 HEVC detail
  image when refreshed. Unstable tiles are neutral. A refresh is rate-limited
  to one per 500 ms. It runs for new coverage of at least eight tiles, all
  tiles becoming stable, empty coverage, or periodic refresh. Between IDRs
  the server sends just metadata. This is a tiled validity mask over a shared
  residual image, not independent lossless tile coding.
* A version-2 UUID adds a 203-byte bitset after the big-endian generation.
  Bits run in raster order, LSB first. The unused high nibble must be zero.
  Full coverage keeps v1. The client binds each v2 mask to a 30-bit ticket in
  a 64-slot ring and checks both the ticket and detail generation. Expired
  tickets, missing reference pictures or gaps in delayed mode fall back to
  base video. The receiver intersects the transmitted mask with equality of
  consecutive decoded Y and UV tiles. Older clients ignore v2.
* In RGA mode the input is VIDIOC_EXPBUF plane 0 of the ISP NV16 selfpath.
  For the verified tight stride only, RGA2 reads that plane as Y400. A
  synchronous resize completes before QBUF. One RK CMA DMA-BUF is shared over
  SCM_RIGHTS and bound using rknn_create_mem_from_fd and rknn_set_io_mem.
  The worker keeps it alive across requests. The capture process writes no
  new data until the worker replies. CPU reads of the thumbnail use DMA-BUF
  synchronization. An exact comparison and a copy on change remain for the
  cache. RKNN can perform its own layout conversion. The main HEVC job does
  not wait for the result. Failure disables ROI for that session.
* The existing late-job guard now asks for mode 70 unconditionally once
  the last SOF is at least 21.5 ms old. The optional RM10_LAB_ISP_RETAIN=1
  Linux build applies isp-retain.patch after ids.patch. It requires the
  previous completion, sequence and hardware frame ID to agree before
  retaining a FIFO, with one disconnected retry if the ISP advances during
  the poll. The kernel addition has only been compiled. Board tests used
  the userspace guard and installed RC2.4 kernel.

## Reproduction

Use the MPP and RKNN dependencies in [README](README.md). RGA_SDK points
to the include directory from [librga](https://github.com/airockchip/librga/tree/2b32edcb97b601b25683e2941d888c8515da6d55).
Stage the matching libs/Linux/gcc-aarch64/librga.so in ROI_DIR. Keep the
root-owned files and transient broker setup from README. Only the test
service namespace needs /dev/rga and /dev/rk_dma_heap/rk-dma-heap-cma
accessible to the video service account. Do not alias the video service
system heap. Only the private RKNN broker needs the original heap workaround.
Verify test-rga first. Run fixture with generated panel.nv16 as in README.
The input FD in the synthetic test is a CMA copy of the generated luma, so
its CPU time and throughput are not representative of live capture.

Run this from the directory containing the extracted fixture and trace files.
ND must point to this directory in the source tree.

```sh
RM10_GRID=1 sh "$ND/build.sh"
python3 -B "$ND/gaps.py" .
python3 -B "$ND/measure_grid.py" live
python3 -B "$ND/score_grid.py" refx.bin gridx.bin refy.bin gridy.bin
python3 -B "$ND/pad_grid.py" refx.bin gridx.bin refy.bin gridy.bin
clang -O2 -fobjc-arc -I"$ND/../dual422" "$ND/score_metal.m" \
    -framework Metal -framework CoreVideo -framework CoreMedia \
    -framework VideoToolbox -framework Foundation -o score_metal
for name in refx gridx gridy refy; do
    ./score_metal "$name.loop" <panel.nv16
done
```

The reference fixture uses delta 0 and target 60000. The grid fixture uses
delta −6 and target 42600. The test compares a fixed text pane with a moving
pane and a final settled image. Scores are RMSE in Y, UV, left text Y and
texture Y order. The FFmpeg check assumes one missed display frame after
each new detail IDR. The macOS test uses actual VideoToolbox and the
RM10Color bridge before GPU rendering. Decoder scheduling can vary.

pad_grid.py adds HEVC filler before suffix SEI to reach exactly 9,375,000
bytes per 180-frame loop at nominal 60 Hz. Replay uses these already encoded
files. Each measured window covers four complete loops after one warmup.
The separate HDMI trial includes the ISP, encoder and Moonlight transport
with the same Enhanced bridge. Neither measures panel presentation or HID.
