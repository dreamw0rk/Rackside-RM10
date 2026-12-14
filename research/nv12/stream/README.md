# NV12 deltas and hardware HEVC on the Rackside RM10

This experimental viewer runs over an authenticated SSH pipe. It leaves the flash, HDMI bridge, browser client and network listeners unchanged. It sends video only. The regular Rackside user interface remains the KVM control path.

## Build on macOS

Tested on Apple Silicon with Python 3.15, clang, Homebrew zstd, FFmpeg including ffprobe and ffplay, NumPy and Zig 0.14.1. The tests use Python 3.11 or later. The board runs Rackside OS with the Python ustreamer module and librockchip_mpp.so.1. No on-device packages are needed.

Use absolute paths to the unpacked [Zstandard 1.5.7 release](https://github.com/facebook/zstd/releases/download/v1.5.7/zstd-1.5.7.tar.gz) (SHA-256 eb33e51f49a15e023950cd7825ca74a4a2b43db8354825ac24fc1b7ee09e6fa3) and [MPP source at the pinned revision](https://github.com/rockchip-linux/mpp/tree/9b56348cc61393c84662e6d6dd78feae67773a36). The build creates the Zstandard amalgamation in that dependency's source directory. Set ZSTD_PREFIX for a different Homebrew prefix. Set ZIG to the path of zig if needed.

```sh
export ZSTD_SRC=/path/to/zstd-1.5.7
export MPP_SRC=/path/to/mpp-9b56348cc61393c84662e6d6dd78feae67773a36
./build.sh
python3 -B -m unittest -q test_stream
(cd .. && python3 -B -m unittest -q test_compare)
```

The build creates build/tiles.dylib for the Mac and build/tiles.so and build/venc.so for Linux ARM64. The SSH loader uses a private temporary directory. Replay and existing-sink modes drop privileges to kvmd before extracting files. Keep the repository and locally built modules trusted. Never commit images, video, device keys, logs or reports containing captures.

## View over SSH

Use a verified host key and a configured SSH identity. Add --known-hosts FILE and --identity FILE to send.py as needed. Run one pipeline at a time. The sender checks the host key and uses key-based batch login.

**Every --live invocation briefly interrupts KVM twice.** The sender restarts kvmd with the private raw sink from [the paired capture tool](../README.md) and restarts normally on exit. The startup and recovery steps add time to the chosen duration. See the parent README for abnormal shutdown checks. An existing sink can be read without restarting any service by replacing --live with --existing-raw NAME. Use 1080p for the matched comparison.

```sh
set -o pipefail
device=rackside.local

# Lossless viewer. Add --verify to recv.py to run without a window.
python3 -B send.py "$device" nvt --live --seconds 30 | python3 -B recv.py

# Live hardware HEVC Main, Annex B. For AVC use 264 and -f h264.
python3 -B send.py "$device" 265 --live --seconds 30 |
    ffplay -hide_banner -loglevel error -autoexit -an -framedrop -flags low_delay \
           -probesize 32768 -analyzeduration 1 -f hevc -i pipe:0

# Live lossless stream followed by a separate time-matched sample. Metrics only.
python3 -B send.py "$device" match --live --seconds 5 | python3 -B match.py
```

Matched mode runs the first live phase for at most 10 seconds. Then it retains up to 16 pairs in RAM, falling back to four on a pairing timeout. It requires equal source dimensions and capture timestamps for every H.264 access unit, starting with an IDR. The host verifies packet sequence, H.264 reference continuity, decoded frame counts and one SHA-256 per reconstructed NV12 frame, including repeats. It compares the actual Direct bitstream to a fresh HEVC encoder fed the same raw samples on the board after the temporary sink closes. No new images are saved by this pipeline. This is a short startup comparison. An IDR can account for almost all the bytes in a static sample.

## Repeat the controlled benchmarks

The input is one previously captured, tightly packed 1920×1080 frame. All generated video stays private. No service restarts occur. The producer runs without pacing. All three encoders receive exactly the same procedural 300-frame desktop sequence at nominal 30 fps. Each phase lasts 60 frames. The phases are still, pointer motion, scrolling by 10 pixels, moving a copied window and settling. The separate --odd sequence starts cold and uses 9-pixel scroll steps with chroma positions rounded to whole rows.

```sh
set -eu
umask 077
device=rackside.local
base=/path/to/frame-000.nv12
out=$(mktemp -d)
mkdir "$out/main" "$out/odd"
record_replay() {
    dest=$1
    shift
    python3 -B send.py "$device" --replay "$base" "$@" > "$dest.es" 2> "$dest.log"
}
for size in 16 32 64; do
    record_replay "$out/main/d$size" nvt --tile "$size"
done
record_replay "$out/odd/d32" nvt --odd
for codec in 264 265; do
    for rate in 20000 10000; do
        record_replay "$out/main/v$codec-$rate" "$codec" --kbps "$rate"
    done
    record_replay "$out/odd/v$codec-20000" "$codec" --odd
done
python3 -B bench.py "$base" "$out/main" --previews "$out/png"
python3 -B bench.py "$base" "$out/odd" --odd
```

To create an offline report, save stdout from an independently authorized matched run as live.json. The generated report embeds earlier replay previews. Keep the directory private.

```sh
python3 -B report.py live.json "$out/main/metrics.json" "$out/odd/metrics.json" "$out/png" "$out/report"
```

## Codec and validation

- NVT3 assumes an ordered, reliable stream. Each stream and each geometry change start with a complete Zstandard-compressed NV12 frame. Identical buffers emit zero bytes. A receiver holds its last frame until another packet arrives. The display thread refreshes locally at 30 Hz.
- The little-endian 42-byte header in nvt.py carries geometry, tile size, flags, two tile counts, sequence, lengths, capture time and two CRC32 values. Sequence advances on transmitted frames only. Invalid length, checksum, reference or tile order is fatal. Reconnect for a new key. The SSH transport authenticates the peer and protects the stream.
- Each dirty tile has a 16-bit row-major index and opcode. Opcode 0 carries Y then UV, 65535 carries the XOR against the same tile, and the other valid codes describe a copy from the immutable previous frame. At edges, tile dimensions are clipped to the picture. Zstandard level 1 compresses the entire update.
- A sparse luma search proposes a displacement within ±64 pixels. At odd offsets both adjacent chroma positions are tried. Copies require exact byte matches for both planes. Failing a match only costs bytes. High-entropy or rapidly changing scenes may be expensive. There is no bandwidth cap or adaptive fallback.
- The replay AVC adapter reproduces Rackside's 1080p MPP settings (Constrained Baseline 4.1, VBR, GOP 0, 60 fps rate control). HEVC uses Main with the same rate control. The replay uses separate MPP contexts and a CPU copy into a DRM buffer. Only matched mode measures the production Direct H.264 path.
- Sizes include NVT3 framing or Annex B video. Transport, control data and SSH module uploads are excluded. Times cover encoder calls and buffer handling, excluding network and display. PSNR pools squared error over all samples of Y or interleaved UV. A null PSNR denotes zero error. Edge errors count absolute Y differences of at least five on either side of source transitions of at least 32 levels. All measurements precede color conversion. The baseline NV12 already has 4:2:0 chroma.
