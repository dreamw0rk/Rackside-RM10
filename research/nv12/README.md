# NV12 and Direct H.264 on the RM10

Compare frames from the same uStreamer capture on Rackside OS. The device exports a short H.264 sequence beginning at an IDR, plus its first and last NV12 source frames. The host checks the H.264 reference sequence, decodes the selected frames and measures errors on the original 8-bit Y, U and V planes. The tool does not open a second capture device. It requires no firmware build.

## Capture

Use a trusted network and the RM10's SSH key login. Choose a static test screen without personal data. The capture, PNGs, H.264 sequence and self-contained HTML all contain screen content. Keep them private and outside the repository.

The host needs Python 3.10+, NumPy, FFmpeg with trace_headers and ffprobe. The device uses the Python ustreamer module shipped with Rackside OS. Run from this directory in a new shell, changing the hostname to the address on the front panel if necessary.

```sh
umask 077
device=root@rackside.local
out=$(mktemp -d)
ssh -T "$device" python3 -I -B - --check < capture.py
```

The following command **interrupts KVM sessions**. It restarts kvmd with a temporary, private raw sink, removes the override once the running service has loaded it and restarts kvmd normally before transmitting data. A client may need to reconnect. Current session settings may reset to the configured defaults. No change is made to the firmware or the HDMI bridge.

```sh
ssh -T "$device" python3 -I -B - --temporary-raw --frames 16 < capture.py > "$out/pair.dat" &&
python3 compare.py "$out/pair.dat" "$out/result"
printf '%s\n' "$out/result/compare.html"
```

When a raw sink has already been enabled by the operator, substitute `--existing-raw kvmd::ustreamer::raw` for `--temporary-raw` using the actual sink name. That mode leaves the services untouched. Both modes request an IDR if one is needed.

Use `--frames 1` for one IDR pair. A longer run can use up to 180 access units within the 10-second capture timeout and 32 MiB bitstream budget. Optional `--require-sha256 HEX` accepts only a sequence where **every encoded packet** has a corresponding raw frame with that exact hash, including row padding. The check fails closed if a reader misses a frame. A clock, caret or cursor can also invalidate a strict static test.

After an abnormal termination, check `systemctl is-active kvmd`, the test-only file `/etc/kvmd/override.d/97-nv12-compare.yaml` and the object `/dev/shm/kvmd::compare::raw`. A normal run leaves neither. If the program was forcibly killed, inspect the test file and remove only its own override before restarting kvmd. Never replace the operator's override.yaml.

## Interpretation

- Matching requires equal dimensions, grab_begin_ts and grab_end_ts for both samples. RAW and H.264 are published by separate workers. Their latest buffers may hold different frames.
- Only the first and last timestamps are paired by default. Equal endpoints alone cannot rule out changes between them.
- The host checks access unit lengths, one slice per picture, sequential frame_num with resets at IDRs, I/P order, no B-frames and valid decode. This is specific to the RM10 MPP stream. A missing reference invalidates the sequence.
- PSNR uses peak 255. A null PSNR with zero error means identical samples. Edge statistics select both sides of horizontal and vertical luma steps of at least 32 in the source. They cover all strong edges, including icons and letters. An error of five levels is a reporting threshold, not a perceptual test.
- RGB previews assume limited-range BT.709 by default. Pass `--matrix bt601` for another rendering. Color conversion does not affect measurements. NV12 is already 4:2:0. This comparison isolates the encoder and decoder and cannot measure HDMI conversion losses, transport issues or browser scaling.

Run the offline tests with `python3 -B -m unittest -v test_compare` from this directory. The integration fixtures require the libx264 encoder. They contain synthetic data only.

## Lossless streaming and HEVC

See [the experimental SSH viewer and benchmark](stream/README.md) for exact NV12 deltas, hardware HEVC and comparisons against Direct H.264.
