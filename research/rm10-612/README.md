# RM10 Linux 6.12 laboratory build

**Experimental. Two trials using early HEVC transmission ended in
unexpected board resets. The first trials failed to capture HDMI. A later [diagnostic boot](#hdmi-follow-up-on-december-15) succeeded.**
Keep the normal boot image and OS unchanged. This directory contains build
tools only. It does not install the kernel, modify partitions or start a test.

## Build on ARM64 Linux

Use a disposable, empty directory on a case-sensitive filesystem outside this
checkout. The tested environment was Debian bookworm arm64 with build-essential,
curl, git, bc, bison, flex, libssl-dev, libelf-dev, python3, cpio, rsync, kmod,
openssl, u-boot-tools, device-tree-compiler, xz-utils, lz4, zstd, ca-certificates
and patch installed.

```sh
commit=470f9dccbdc42e7b8a824d0a5c5640a10e9457d2
curl -fLsS "https://codeload.github.com/rockchip-linux/kernel/tar.gz/$commit" -o kernel.tgz
JOBS=8 /path/to/Rackside-RM10/research/rm10-612/build.sh kernel.tgz
(cd fit && sha256sum -c SHA256SUMS)
```

The script checks the archive digest, rebases two contexts in a private copy
of the Rackside patch series, ports the touchscreen, LT86102SXE and LT6911C
callbacks and disables the unused ISP and VPSS graph. The original graph
panicked in rkisp_runtime_resume when udev probed a camera device. The RM10
capture node is stream_cif_mipi_id0. The 6.12 tree already has the VEPU511
split flag offsets. The dtb preserves RKCIF, LT6911C and the HDMI splitter.
The test image includes a GPIO character device variant of lt86102d. It
requests GPIO4 pins 7 and 8 and checks the chip label. In the third trial the daemon started but
could not read the capture chip EDID. Wi-Fi is unavailable in
the test image. The normal 6.1 system, its modules and its daemon are unchanged.

## Optional VEPU511 experiment

Use `RM10_LAB_MAC=1 RM10_LAB_SLICE_IRQ=1` for the diagnostic build with
the 16:10 profile and the separate VEPU511 patch. Both switches default
to off. Check the Image and FIT hashes for each build. The unpatched
and patched trials intentionally have the same uname release, since
existing lab clients require that value. The hardware log must show
`RM10 HEVC single early slice IRQ enabled` on the first matching task.
The patch checks the exact driver source digest before and after application.

The 511 format in Rockchip MPP (osal/inc/mpp_device.h and
mpp/hal/rkenc/common/vepu511_common.h) encodes length in bits 0–29,
last in bit 30 and stream ID in bit 31. The vendor kernel used bit 31
as the last flag. For this video-only experiment the driver normalizes
the flag in its internal queue and returns the video format to MPP.
It acknowledges the slice interrupt after draining the length FIFO.
For HEVC at 2304×1440 with a 72×23 CTU split it masks further slice
notifications after the first result, leaving frame completion,
watchdog and error interrupts available. The final length is collected
on frame completion. The next control block supplies a fresh interrupt mask.

On the unmodified kernel the VEPU interrupt count jumped by 161445
in 138130 microseconds just before loss of board connectivity. The
console logged I2C timeouts several seconds later. This ordering alone
cannot establish which silicon flag triggered the storm or explain an
earlier single slow encoder call. The changes were tested as a set.
Do not reuse this patch for simultaneous JPEG/video streams or other
SoCs without reviewing the stream ID, interrupt and FIFO semantics.

## Optional Rackside LT6911C checks

Set RM10_LAB_LT6911_GUARDS=1 independently of the encoder change to
apply rackside-lt6911c.patch after the port to 6.12. This variant was
compiled on ARM64, but was not present in the HDMI trial. That trial used
the existing Rackside driver with a working resolution IRQ and no
plugin-det GPIO in the live device tree. Register the optional IRQ only
when present and valid. Quiesce IRQs or the polling timer before work
cancellation on remove and failed probe. Reject nonzero DV timing pads.

This addresses probe diagnostics and cleanup. It does not change HDMI
registers, CSI receiver startup, format, slice handling or timing delays.
The driver's enable_stream only logs requests. Check CSI receiver events
relative to stream start and the first complete buffer before changing
any bridge programming. Validate cold boot, signal loss, relock, client
restart and rollback on a separate test boot before adopting this patch.

## Rollback design and observations

The tested board had Rackside OS 0.27.0 with only active slot a. Its running
6.1 kernel lacked kexec. We compared off-device SHA-256 backups of the complete
32 MiB boot and recovery partitions before the test. The test used the
[one-shot recovery path](../own-kernel/README.md) with U-Boot and boot left
unchanged. The development init mounts the existing a.squashfs read-only,
uses a tmpfs overlay and has no slot installation or boot synchronization
code. The normal OS boot-sync service sees the original boot image. The trial
is specific to this layout. Its fit/trial.img is unsuitable for system updates.

A kernel panic requests a reboot after 10 seconds. A child started immediately
before systemd requests a reboot after 1,200 seconds. This cannot recover a
hang before init or a fully locked processor. A subsequent normal boot selects
the original kernel. The operator must also restore the saved recovery partition
and verify it independently. Boot selection does not restore recovery bytes.
During both successful test boots recovery was restored and read back before the
motion trials. The normal 6.1 kernel was verified after the resets.

A timed-out I2C transfer to 0x38 was logged during the final reset. No
cause has been confirmed. Prioritize a serial console, a reliable EDID read
and repeated local encoder tests without streaming before any further deployment.
See [Moonlight](../../src/moonlight/README.md) for transport and timing details.

## HDMI follow-up on December 15

A subsequent diagnostic boot used the same kernel Image and dtb as in the
third trial, with an updated initramfs. Set `RM10_LAB_MAC=1` when running
build.sh or make-fit.sh to enable verbose GPIO character device diagnostics
and the optional [headless fallback](../../src/lt86102d/README.md) for that
image only. Leave the variable unset to retain the regular EDID policy.

On this boot, both TX1 EDID blocks were read successfully at startup and
again after a controller restart. Neither read needed the fallback. HDMI
capture delivered 2304×1440 NV12 at 59.94 Hz. The CSI-2 receiver logged
ECC/CRC events at stream start. The lab ran for about 210 seconds and was
rebooted normally into 6.1.172. The earlier resets with network streaming
remain unexplained. No recommendation to replace the normal boot follows.

The [GL.iNet RM10 source](https://github.com/gl-inet/kernel-6.1/blob/72f030f46063a2b69395f73d0ac9d28081dd0dfc/drivers/media/i2c/lt6911uxc.c)
uses a different compatible string and resolution GPIO binding. Verify its
translation unit in a disposable configured tree after the kernel build.

```sh
rev=72f030f46063a2b69395f73d0ac9d28081dd0dfc
curl -fLsS "https://raw.githubusercontent.com/gl-inet/kernel-6.1/$rev/drivers/media/i2c/lt6911uxc.c" -o gl-lt6911uxc.c
python3 /path/to/Rackside-RM10/research/rm10-612/check-vendor.py linux gl-lt6911uxc.c
```

The checker adapts the verified source in a temporary directory and
compiles one translation unit with warnings treated as errors. Its patch
adds get/query DV timings on pad 0 and input status on the video ops.
The resolution worker takes the existing mutex and publishes complete
progressive timings only after checking I²C transfers, porch totals,
pixel clock, size and rate. A query reports detection errors, while
get returns the last valid active mode. Both read cached values. There
is an initial sample, followed by updates on the vendor resolution IRQ.
The checker also handles regulator-enable errors and synchronizes the
resolution worker before destroying its mutex.

Run the callback tests in a Linux environment with the UAPI headers.

```sh
gcc -Wall -Wextra -Werror -fsanitize=address,undefined -o /tmp/gl-check test-gl-timings.c
/tmp/gl-check
```

This is a compile-only port. The test exercises cached signal states, not
physical I²C. The vendor DT compatible string, GPIO handling, supply names,
runtime power sequencing, vendor misc interface and resolution events
require a separate hardware review. The HDMI experiments use the Rackside
LT6911C driver throughout. The optional VEPU patch does not install
or load any GL.iNet driver.

For a bounded encoder-only run with the existing synthetic test assets and
an idle device, from src/moonlight use the following commands. Use join
only on the matching opt-in kernel. Each invocation checks the active
encoder sessions, runs under kvmd in a temporary RAM directory and requests
a private network namespace. No HDMI pixels are read by this program.

```sh
test/encoder-only.sh HOST SSH_IDENTITY KNOWN_HOSTS whole 600
test/encoder-only.sh HOST SSH_IDENTITY KNOWN_HOSTS join 600
```

The timing pairs are median and p95 in milliseconds. Join records the first
MPP callback, waits for the complete access unit and validates split markers
without sending any frames. Throughput includes Python setup, synthetic
drawing and hashing. Peak temperatures are sampled every 30 frames.

## Direct CSI-2 and line capture experiment

For the disposable RM10 6.12 trial use RM10_LAB_MAC=1,
RM10_LAB_LT6911_GUARDS=1, RM10_LAB_SLICE_IRQ=1 and RM10_LAB_CSI_LINE=1.
The fourth switch checks the exact post-port source and applies
[csi-line.patch](csi-line.patch). All switches default off. The HDMI
tests below use the Rackside LT6911C port and RKCIF directly. No GL.iNet
driver, ISP graph, DVBM engine or custom HDMI register write is involved.

### Receiver diagnostics

The CSI host now resets counters before enabling interrupts. For a
single RV1126B receiver the two stop records contain the IRQ number,
receiver start, first observed CIF SOF, first and last error timestamps
in monotonic ns (0 if absent), pre-SOF event count and status OR,
post-SOF event count and status OR. Status words are hex. Existing error
logging, notifications and IRQ masks are preserved. No SOF means that
the session cannot be classified. Compare with the per-frame timestamps,
not the rate-limited console messages.

### Ownership and end-of-frame

The RV1126B receiver can wake the capture thread partway through a frame.
The downstream RKCIF driver returns a sync_file descriptor in the four
timecode.userbits bytes when low_latency is enabled. The lab requires
a valid rkcif fence for every early dequeue. A missing end or cancellation
signals an error rather than success. The instrumented kernel also fixes
a debug read of a transient fence, release of an already installed fd
number, and parsing of the low_latency sysfs value.

A critical overload test returned stale rows and a vb2 warning with
the default RV1126B dummy sink disabled. The launcher now checks that
is_use_dummybuf is enabled for every line trial. The kernel's final guard
also rejects an early start without it. The measurements used that setting
on the board before this extra guard was compiled. With the dummy sink,
intentional overload resulted in skipped sequences, no stale row markers
and no second warning. A spare sink does not prevent every possible DMA
or synchronization failure. Never give an unfinished whole frame to MPP.

### Repeating a controlled measurement

Use a private lab system with the temporary kernel, idle video and encoder,
and KVM stopped. The runner does not change services or boot selection.
The probe needs a progressive 2304×1440 NV12 input on the first video node.
It sends no HID input, saves no video and has no network transport. Build
on the host with the same MPP_SRC, RM10_LIB and Zig as src/moonlight.

```sh
./build-line-probe.sh ./line-probe
python3 -B -m unittest discover -s . -p 'test_line_stats.py'
```

Stage the binary as /run/rm10-line/probe owned by root, mode 0755.
Run line_lab.py on the test system as root. It opens read-only sysfs
descriptors, launches the probe as kvmd and restores the three controls
in a finally block. The arguments are sessions, frames, wake line,
upper height and mode. Use an isolated test boot and check the matching
image hash first. The release alone does not identify the patch set.

```sh
python3 -I -B line_lab.py 1 450 0 0 6 > whole.log
python3 -I -B line_lab.py 1 450 576 448 7 > bands.log
journalctl -b -k -o cat | grep 'rm10-csi ' > receiver.log
python3 -B line_stats.py whole.log
python3 -B line_stats.py bands.log --journal receiver.log
```

Modes 0 and 1 measure timestamps and verify copied rows. Mode 2
encodes the upper region only. Mode 3 is a slow sequential stress test.
Mode 4 encodes a complete copied frame. Mode 5 overlaps two copies.
Mode 6 uses a full DMA-BUF after capture. Mode 7 compares DMA cropping
against a synthetic copied reference first. It then copies only the
upper rows of each early dequeue into private RAM. After the end fence,
a second HEVC context reads the lower crop directly from the DMA-BUF
with full vertical stride. The buffer is held until MPP returns. A marker
in every upper Y and UV row detects stale slots, even on static HDMI.
The copy is also compared in full with those rows after the fence.
Discard a trial on any mismatch, timeout, new warning or fence failure.

Timing triples are p50, p95 and max from numeric output. Eight initial
frames are excluded per session, except from integrity and sequence checks.
The two HEVC outputs are independent coded pictures. They cannot be
concatenated into one HEVC frame or used by an unmodified Moonlight client.
This is a capture-to-encoder experiment, with no network, decode, display,
or visual quality measurement.

## One HEVC picture with an early upper slice

See [PICTURE.md](PICTURE.md) for the dedicated Moonlight test. It uses
the same 6.12 line/fence patch, a new guarded capture executable, two
VEPU511 contexts and independent HEVC slices. See the [GOP 60 trial](PICTURE.md#predicted-pictures)
for an opt-in software gate in rk_dvbm and a motion test of P slices.
The ordinary live server and normal full-frame capture remain unchanged.
