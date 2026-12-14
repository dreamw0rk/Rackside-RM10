# RM10 Linux 6.12 laboratory build

**Experimental. Two trials using early HEVC transmission ended in
unexpected board resets. The 6.12 trials did not obtain stable HDMI input.**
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
requests GPIO4 pins 7 and 8 and checks the chip label. The daemon started but
could not read the capture chip EDID on this kernel. Wi-Fi is unavailable in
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
