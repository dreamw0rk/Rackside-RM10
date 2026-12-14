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
