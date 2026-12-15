# RM10 color for Moonlight Enhanced 1.3.9

This source overlay targets the Apple Silicon Metal renderer in
[Moonlight Enhanced v1.3.9](https://github.com/skyhua0224/moonlight-macos-enhanced/tree/v1.3.9).
The integration script checks the SHA-256 of the original renderer before
generating files. It never edits an installed app or the upstream source.

## Offline check

Use an Apple Silicon Mac, clang, Python 3 and FFmpeg with hardware HEVC.
Pass the unmodified renderer from the pinned release.

```sh
renderer="$SRC/Limelight/Stream/VideoDecoderRenderer.m"
bash verify.sh "$renderer"
```

The test builds RM10Color and the actual Metal kernel extracted from that
renderer. It sends a synthetic IDR through VideoToolbox and checks all 1440
rows of the resulting RGBA texture with an identity color matrix. It also
checks fallback on a frame gap, a single changed luma byte and a missing
generation. It needs no paired host. It does not compile the full Xcode app.

## Source integration

Generate a new directory with `python3 integrate.py "$renderer" "$OUT"`.
Use a separate development checkout of the pinned release. Replace its
Limelight/Stream/VideoDecoderRenderer.m with the generated file, placing the
four generated headers beside it. The generated shader.inc is test input only.
Follow the [upstream build instructions](https://github.com/skyhua0224/moonlight-macos-enhanced/blob/v1.3.9/README.en.md)
with a separate development bundle identifier. Enable the environment variable
`RM10_ADAPTIVE_422=1` in the Run scheme. Use Metal, 2304×1440, HEVC Main
8-bit SDR without HDR, 10-bit SDR, YUV 4:4:4, upscaling or interpolation.
These changes have yet to be verified in the full app on a live stream.

The primary image stays in its original VideoToolbox surface. The bridge
recognizes only this experiment's HEVC suffix SEI. A serial submission hook
schedules at most one extra decode at a time. The primary decoder never waits
for the additional decoder. The frame callback requires the correct generation
and, for delayed detail, two consecutive equal primary frames. It reconstructs
UV into a bounded IOSurface pool. The existing Metal kernel uses the texture's
actual height. The luma texture and display queue remain unchanged. If the
format, key, frame, timing or texture is unsuitable the ordinary plane wins.
Unlike the numerical probe, this asynchronous design may show the base on the
first frame of a generation. Measure it independently before comparing latency.
