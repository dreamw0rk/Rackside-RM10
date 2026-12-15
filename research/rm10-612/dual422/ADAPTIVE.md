# Adaptive 4:2:2 over Moonlight

For the opt-in per-tile SEI and DMA-BUF variant see [GRID.md](../npu-roi/GRID.md).

This is a live companion to the [synthetic dual encoder bench](README.md).
The first hardware trial used the 6.12 RC2.2 image with DVBM at 2304×1440.
That trial used temporary RAM overlays. [RC2.3](../SLOT.md) integrates the
server, adaptive encoder and web controls into the board image.

## Pipeline

* The ISP mainpath keeps its original imported DMA buffer and early VEPU511
  submission. A separate unprivileged process reads NV16 on the ISP selfpath.
  It requires the expected driver, stride, plane count and size. A missing
  auxiliary path leaves the regular stream operational.
* The worker compares the full chroma plane. A changed plane invalidates
  the cached generation. After 150 ms of matching chroma it packs signed
  vertical differences into one 2304×480 NV12 buffer with NEON. MPP encodes
  an independent HEVC IDR at most twice per second. Repeats may reuse this
  IDR. Re-execution isolates MPP file descriptors and the owner's DVBM jobs.
* The main process appends a bounded HEVC suffix SEI with a private UUID.
  It carries an IDR with a generation number or just the generation number.
  Data uses the existing encrypted Moonlight video connection. Clients without
  this extension display the base HEVC Main stream.
* With a positive wait, a tag must match the current ISP start within 250 µs.
  With wait set to zero, the immediately preceding SOF can also match if the
  spacing is below 19 ms. Bit 31 then requires the receiver to compare the
  decoded Y and UV bytes of consecutive primary frames. Zero wait always sets
  this guard, including on same-SOF hits. Late, missing or unverified details
  leave the current base intact. Equality of two lossy base frames cannot prove
  equality of two HDMI inputs.
* Both HEVC pictures are lossy. The reconstruction assumes the main ISP
  output represents the vertical pair average. The live capture established
  concurrent NV16 and NV12, not an exact ISP chroma filter or an RGB reference.

## Build

Use the matching RC2.2 kernel, MPP headers and library. Set MPP_SRC, RM10_LIB
and ZIG as for [the ISP trials](../ISP.md). From the repository root run

```sh
export RM10_ADAPTIVE_HEADERS="$PWD/research/rm10-612/dual422"
RM10_PROBE=picture-probe RM10_HEVC_ADAPTIVE=1 \
    sh research/rm10-612/build-line-probe.sh /tmp/picture-adaptive
```

The picture binary, rc2/control.py, lt86102d, the sys-apply helper, system API
and system web assets must be deployed together. RC2.3 stores the settings in
**/userdata/system/rm10-hevc/video** and rebuilds the encoder's runtime copy
under /run on startup. The target resolution is an HDMI EDID preference.
Changing it interrupts HDMI and can require a remote desktop reconnect.
The controller checks for a matching signal and restores the old preference
if the check fails. The other three timings use the full-frame path. The
adaptive option requires DVBM and 2304×1440. Only this timing was tested live.

For the Mac numerical probe export ML_CLIENT pointing at the known compatible
moonlight-common-c tree and use a private build directory from the probe setup.
The paired client needs build/private with its existing client key and pinned
server certificate. Keep that directory outside version control.

```sh
cd src/moonlight
mkdir -p build
RM10_VIEWER=1 sh test/build-probe.sh
python3 -B test/run.py "$RM10_HOST" live --display --mac 2304 --mbps 60 --seconds 28800
```

The optional viewer uses SDL2 and Accelerate. F8 toggles input, initially off.
Focus loss releases pressed keys and buttons. F9 toggles the displayed chroma
with both decoders still running. F11 toggles fullscreen. Close the window to
end the session. The viewer has no audio playback. It uses the existing PIN
pairing and refuses a busy host. Run without RM10_VIEWER for the headless
probe. For an instrumented network build use test/build-net-probe.sh instead
of test/build-probe.sh in an empty build directory.

For a separate native Metal integration see [Enhanced](enhanced/README.md).
The regular application does not interpret the private SEI.

## Reproducibility

Run build.sh in a scratch directory for the SEI and residual tests, ARM64
inspection utility and synthetic pair receiver. Run check-view.sh in the
same scratch directory with ML_CLIENT for the offscreen viewer checks.
The original live probes ran 25 s each. For the numerical archive run

```sh
python3 adaptive_report.py /path/to/metadata baseline23 fast23 --seconds 21
```

This replays hardware start checks, ingress and delivery timestamps, clock
interpolation, dropped capture sequence numbers and frame-by-frame receiver
status. Status 44 means the equality guard rejected a candidate. FPS is the
decoded frame rate. Durations end at decoded or reconstructed frame readiness.
They exclude display wait, scanout and input. In the two 21 s intervals the
regular path achieved 59.945 FPS and 20.837 ms median. Adaptive achieved
58.612 FPS and 22.028 ms median with 844 enhanced pictures out of 1231.
DVBM started early on every measured picture in both trials. No measured
picture sent a UDP prefix before capture completion.
