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

The check verifies the source digest and adapts the I²C probe, V4L2
subdevice state and interval callbacks and string copying. The vendor source
still has four warnings including unchecked regulator enables. It lacks
query_dv_timings, g_dv_timings and g_input_status. No replacement driver
was registered. The lab retained the Rackside LT6911C implementation.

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
