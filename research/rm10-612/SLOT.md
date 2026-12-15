# RM10 6.12 HEVC RC1

This is an unsigned local Rackside OS 0.27.0 derivative. Keep the working
6.1.172 slot, the original boot and recovery images, and an independently
verified copy of the signed base off the board. Use a wired connection to
the board. The slot FIT, installed Moonlight entry point and 6.12 Wi-Fi
modules still need a physical boot test.

## Two independent targets

* A temporary recovery FIT from `make-fit.sh` uses a RAM overlay and an
  automatic reboot. Only this setup has run the [live ISP test](ISP.md).
  The normal timer is 1,200 seconds. An explicit `RM10_LAB_SOAK=1` build
  with `RM10_LAB_IDS=1` sets both an 8,400-second timer and the matching
  kernel argument. Keep it separate from every slot image.
* The A/B FIT from `slot-fit.sh` uses the original slot-aware init. It has
  no diagnostic timer or Wi-Fi mask. The system includes Direct Hybrid 2.1.2,
  an opt-in Moonlight server, compatible uStreamer, HDMI service, kernel
  modules and lab probes. The normal server uses completed frames. Profile
  23 requires an isolated lab boot, an idle ISP and encoder, a stopped KVM,
  and a successful hardware qualification. Do not run it alongside KVMD.

## Build and verify offline

Use the ARM64 Linux environment and pinned kernel from [README](README.md).
Use new, empty staging directories. Build the native Hybrid and Moonlight
artifacts in the source tree first. Use the three ARM64 probes described in
[ISP.md](ISP.md) under the names `picture`, `synth` and `isp-source`.
The host that assembles the image needs squashfs-tools 4.7.5 and an
OpenSSL build with ML-DSA verification. The base signature covers the
upstream manifest only. The generated checksum detects local file changes.

```sh
lab="$repo/research/rm10-612"
export RM10_LAB_MAC=1 RM10_LAB_SLICE_IRQ=1 RM10_LAB_CSI_LINE=1
export RM10_LAB_LT6911_GUARDS=1 RM10_LAB_ONLINE=1 RM10_LAB_DVBM=1
export RM10_LAB_ISP=1 RM10_LAB_IDS=1
bash "$lab/build.sh" kernel.tgz
mkdir stage slot-fit
bash "$lab/slot-modules.sh" linux "$aic_archive" stage
bash "$lab/slot-fit.sh" linux slot-fit
python3 -B "$lab/slot-image.py" "$base" "$manifest" "$signature" \
  slot-fit stage/system "$probes" rm10-6.12-hevc-rc1.squashfs
sha256sum -c rm10-6.12-hevc-rc1.squashfs.sha256
python3 -B "$lab/check-slots.py" "$base" rm10-6.12-hevc-rc1.squashfs
```

The last test runs unprivileged on Linux. It uses the actual slot code
from init.c, the OS slot controller and both FITs. It substitutes ordinary
files for boot storage and stubs the root mount. It checks the return from
an unconfirmed B, an explicit return to A after confirming B and rejection
of a truncated B FIT. It cannot test the board ROM, eMMC reliability,
physical module loading or power loss.

## Rollback and first use

Check `/usr/libexec/rm10/os-slot status` before any change. Preserve the
known-good active slot A. A future local install into B must use the
Rackside slot controller with a verified squashfs. Never copy the squashfs
onto the boot partition. The two systems share one boot FIT. Switching it
can cause an additional reboot. Keep power connected and a hardware
recovery route available in case the shared FIT is damaged or init cannot run.

OS health checks confirm a healthy trial automatically after a 60-second
hold. They do not test Moonlight, video quality or network reachability.
If a consumed trial remains unconfirmed, the next boot selects A. The
userspace guard requests a reboot after 600 seconds. If B has already
been confirmed, check that A is still the previous image, run
`/usr/libexec/rm10/os-slot try` from B and reboot to try A. Verify the
active and booted slots, kernel, recovery hash, service state and HDMI.
Preserve the pairing state separately from the system images.

After a successful slot boot, use a direct SSH session from the client
on the private IPv4 LAN. Run `/usr/libexec/rm10/hevc/moonlight` as root
with one argument from `start`, `status`, `pin`, `stop`. Close other viewers
first. Use a terminal for the PIN prompt. Runtime state and pairings are
volatile. The server stops after eight hours or at reboot.

## Two-hour diagnostic plan

Build the separate recovery FIT with the extra guard described above.
Verify its hash, both original partition hashes and the backup before use.
Reserve a maintenance window for two hours of HEVC plus qualification,
reconnects, recovery and service checks. Run a local and a short network
control before the long capture. Use profile 23 and a limit of 432,180
jobs for 7,200 seconds at 59.94 Hz. The launcher checks the remaining
guard time. The ordinary live test and oracle modes retain the 2,000-job
limit outside this extended profile. Record numeric timestamps, SOF gaps,
temperature and memory. Check hardware frame identity, CSI status, MPP
errors and successful release of the HDMI lease on every reconnect.
After restoring 6.1 and pairings, run a fresh Moonlight decode smoke test.
For the long trace use `native_stats.py DIR ispb23 --seconds 7197` to
exclude two seconds of startup and the final second.
