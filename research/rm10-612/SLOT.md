# RM10 6.12 HEVC RC2.10.4 LAN

> **Experimental Rackside slots.** If you have a factory GL-RM10 and want to use Prizma, [check first-install availability](../../docs/prizma/first-install.md). These research images are separate from Prizma OS.

RC2.10.4 keeps the RC2.10.2/RC2.10.3 RT `PREEMPT` kernel, ships the optimized
[CPU Adaptive 4:2:2 worker](dual422/ADAPTIVE.md) (band-level `memcmp` with
selective NEON writeback, row-major fused packing, partial-dirty IDR reuse,
and -552 KB peak RSS), and changes DVBM auto-recovery in `rm10-isp` from a
single retry per supervisor lifetime to a 10-minute cooldown after idle release.
Only the main stream uses VEPU511. This image has passed offline slot checks
and has not yet been flashed onto the board.

This is an unsigned local Rackside OS 0.27.0 derivative. Keep the working
6.1.172 slot, the original boot and recovery images, and an independently
verified copy of the signed base off the board. Use a wired connection to
the board. The slot FIT and Moonlight entry point have booted on the RM10. Wi-Fi
data transfer on the RM10 and extended RC2.1 endurance remain untested.

## Two independent targets

* A temporary recovery FIT from `make-fit.sh` uses a RAM overlay and an
  automatic reboot. Only this setup has run the [live ISP test](ISP.md).
  The normal timer is 1,200 seconds. An explicit `RM10_LAB_SOAK=1` build
  with `RM10_LAB_IDS=1` sets both an 8,400-second timer and the matching
  kernel argument. Keep it separate from every slot image.
* The A/B FIT from `slot-fit.sh` uses the original slot-aware init. It has
  no diagnostic timer or Wi-Fi mask. RC2 includes a private opt-in Moonlight
  server with a completed-frame mode and a hardware DVBM mode. These are
  new integration paths. The earlier timing results used a separate boot.
  No performance result from that test establishes the latency of RC2.

## Front panel

On the RV1126B with a 24 MHz reference, the single-lane 456 Mbps
SPD2010 panel uses the fixed divide-by-two PLL path from the 6.1 BSP.
The 6.12 driver tried to program an extra divider at analog index 0x2a.
The five-bit address field mapped it to 0x0a. With a feedback divider
of 76, a line of 180 RGB888 pixels took about 5 µs on the wire. With
38 it takes about 10 µs, including packet overhead. The line period
stays near 32.6 µs in both cases.

`rm10-dsi-phy.patch` selects the fixed divider for this mode and
skips the aliased write. The build runs `test-dsi-phy.sh` against the
patched driver with simulated registers before compiling the kernel.
On a test RM10, the median line burst changed from 4.958 µs on RC2.10
to 9.917 µs on RC2.10.1. The clock and menus were readable and touch
input worked after reboot. Check the picture on the physical panel
after boot and after touch wake. A valid framebuffer, TE pulses and the
reported link bandwidth can all look normal with the wrong divider.

## Board control

The panel displays Moonlight status from `/run/rm10-moonlight/state/screen.json`.
When pairing, start the request in Prizma, check the peer address on the
unlocked RM10 panel and enter the four digits within 45 seconds. Approval
uses the local panel or the existing SSH command. An established pairing
does not need a new PIN after an update.

The optional board API is disabled by default. Enabling it permits paired
clients on the allowed network to read status, apply the shared HDMI profile
and request RGB. Use only if all paired clients are trusted for these actions.
To enable it on the board, create a root-owned, empty
`/userdata/system/rm10-hevc/inband-control` file with mode 0600 and run
`systemctl start rm10-hevc-ctl.socket`. To disable it, remove that file
and stop both `rm10-hevc-ctl.socket` and `rm10-hevc-ctl.service`. The
paired HTTPS client gets 404 when disabled. A live viewer blocks changes.
An EDID change can briefly interrupt HDMI on all clients.

The socket for the HID helper has a separate purpose. The existing
`kvmd-localhid` account owns the private `mouse` directory and creates
`bridge.sock` there. The Moonlight service can connect as group `kvmd`.
The helper checks the client's UID and service cgroup before handling input.

## Build and verify offline

Use the ARM64 Linux environment and pinned kernel from [README](README.md).
Use new, empty staging directories. Build the native Hybrid and Moonlight
artifacts in the source tree first. Use `build-isp-modes.sh` for the
four [ISP](ISP.md) worker sets. Set `x265_archive` to the absolute path
of the pinned [x265 3.5 source archive](https://deb.debian.org/debian/pool/main/x/x265/x265_3.5.orig.tar.gz).
The helper verifies the digest and builds a private static library with
GCC, G++, CMake, Make and patch on ARM64 Linux. Keep Zig for the other
two programs in each set. Build `rm10-screen` with the [Buildroot
recipe](../../os/package/rm10-screen/rm10-screen.mk) and pinned LVGL 9.6.0.
When building in ARM64 Debian with libjpeg62 headers and libraries, pass
`JPEG_LIBS=-l:libjpeg.a` to make. The signed base ships libjpeg.so.8.
Set `screen` to the resulting ARM64 binary. Set `rgb` to an empty absolute
directory. The RGB kernel module must be built against the same completed
kernel tree as the A/B FIT. Keep `kernel.notes` with the FIT so the packer
can bind the service to that build and its module.
The host that assembles the image needs squashfs-tools 4.7.5 and an
OpenSSL build with ML-DSA verification. The base signature covers the
upstream manifest only. The generated checksum detects local file changes.

Rebuild all four `picture` binaries with the supervisor. The packer
checks their refusal and scheduling diagnostics to catch stale workers.
The release string is unchanged, but enabling `CONFIG_PREEMPT` changes
the module ABI. Rebuild all four Wi-Fi modules and the RGB module.
The packer requires `SMP preempt mod_unload aarch64` on all five.

Multi-mode builds with admission enable `RM10_LAB_ISP_WINDOW`,
`RM10_LAB_ISP_SOF_WAIT` and `RM10_LAB_MPP_RT` by default. For a comparison
with polling, set `RM10_LAB_ISP_SOF_WAIT=0`. To disable the early retry
too, set both ISP flags to zero. The MPP scheduling flag is independent.
These switches leave the PREEMPT kernel configuration in place.
See [the gate replay](VEPU511-SCHEDULING.md).

Check the actual scheduler policies during a stream. MPP workers should
run at FIFO 50 and the main `picture` and encoder threads at FIFO 45 on
CPU 1. The auxiliary encoder uses normal scheduling with nice +10 on
CPU 0. Moonlight uses nice −10 on CPUs 2 and 3. The startup controller
requests CPU 1 for capture and encoder IRQs, CPU 2 for Ethernet and
`schedutil` for CPU frequency scaling. Verify the masks in
`/proc/irq` and the governor in sysfs since these requests are best effort.

```sh
lab="$repo/research/rm10-612"
export RM10_LAB_MAC=1 RM10_LAB_SLICE_IRQ=1 RM10_LAB_CSI_LINE=1
export RM10_LAB_LT6911_GUARDS=1 RM10_LAB_ONLINE=1 RM10_LAB_DVBM=1
export RM10_LAB_ISP=1 RM10_LAB_IDS=1 RM10_LAB_MODES=1
bash "$lab/build.sh" kernel.tgz
mkdir stage slot-fit
bash "$lab/slot-modules.sh" linux "$aic_archive" stage
bash "$lab/slot-fit.sh" linux slot-fit
export RM10_X265="$PWD/rm10-x265"
sh "$lab/dual422/build-x265.sh" "$x265_archive" "$RM10_X265"
sh "$lab/build-isp-modes.sh" "$probes"
cp "$lab/rgb888/Makefile" "$lab/rgb888/rm10_rgb.c" "$rgb/"
kernel="$PWD/linux"
(cd "$rgb" && bash "$lab/rgb888/build.sh" "$kernel" && \
  strip --strip-debug rm10_rgb.ko && bash "$lab/dual444/build.sh")
image=rm10-6.12-hevc-rc2.10.4-lan.squashfs
python3 -B "$lab/slot-image.py" "$base" "$manifest" "$signature" \
  slot-fit stage/system "$probes" "$image" --screen "$screen" --rgb-dir "$rgb"
sha256sum -c "$image.sha256"
python3 -B "$lab/check-slots.py" "$base" "$image"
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

## RC2.4 first-pass DVBM qualification

RC2.4 reuses the verified kernel, live encoder, web UI, profile format and
Moonlight server from RC2.3. Rebuild the **synth** binary, even if the
kernel FIT is unchanged. The two startup controls now wait for the ISP
start counter to change and allow 6 ms of the current frame to elapse
before preparing their synthetic jobs. The kernel still admits a job
only on a new producer frame in its original line window. The observed
ST_ENC bit 20 coincided with a different FIFO slot in a rejected probe.
The precise cause of that hardware status is unresolved. It still fails
qualification.

The scorer checks a single ISP end transition against the matching VEPU
slot. A verified end contributes no line or transition toward the
qualification thresholds. See [ISP telemetry](ISP.md). The service logs
confirmed boundaries separately from discarded attempts.

On the test RM10, 8 of 14 RC2.3 pairs passed the first time. The other
six triggered the old boundary exception. All 28 independent pairs of the
combined revision passed, including five that the previous scorer would
have retried on exactly the same traces. Median elapsed time per pair was
3.71 s on RC2.3 and 3.81 s on RC2.4. This is a startup measurement with
synthetic buffers and a real 2304×1440 HDMI clock. It excludes the rest of
OS boot and does not measure streaming latency.

The RC2.4 trial boot and subsequent confirmed boot each captured the
transition in phase 64, qualified on their first pair and showed zero
unit restarts. Both traces independently reproduce the RC2.3 rejection.
The ISP unit took 5.75 s and 6.05 s to activate during boot. These times
include service startup and contention during boot. The profile, paired
client identity, recovery and the previous slot A matched after reboot.

## RC2.3 persistent video settings

RC2.3 retains the RC2.2 FIT. It packages the [adaptive encoder](dual422/ADAPTIVE.md),
the four EDID preferences, the System video controls and the Moonlight links
on the home and KVM pages. Keep both RM10_GPIO_CDEV and RM10_MOONLIGHT in
the splitter build for kernel 6.12 and the loop-out privacy policy.

The root controller saves a validated profile in
**/userdata/system/rm10-hevc/video** (0600) on Apply. Its one ASCII line holds
adaptive enabled, main cap, text boost, auxiliary quality, idle time, repeat
time, maximum wait and preferred resolution. The fourth field retains its
5–30 range. In RC2.10.3 it selects color quality, with 30 giving the
finest detail. Older images interpret it as an auxiliary Mbps target.
The three timing fields use
milliseconds, milliseconds and microseconds. The main cap of zero follows
the client up to 60 Mbps. A resolution change only commits after the HDMI
signal matches. The HDMI unit reads the preference on startup even when
the Moonlight server is off. The setup unit recreates the encoder's read-only
view in **/run/rm10-moonlight/video** on boot. Missing settings use defaults.
A malformed profile is preserved for diagnosis and reported in System.
The OS image contains no per-board video profile, client keys or pairings.

Before rebooting an older RAM overlay, save its validated profile on that
board or record all eight values to reapply after the upgrade. The new slot
cannot recover a previous boot's tmpfs. Check both files, actual HDMI timing,
requested and ready modes, and client identity after boot. The F9 display
toggle belongs to the separate Mac client.

On the test RM10 the controller restored a 2304×1440 adaptive profile on
the trial and on the following confirmed boot. The web API changed the
repeat interval from 5000 to 4900 ms and back before the second boot.
Both copies matched the API after each change and the restart. The trial
discarded two ISP boundary samples and then qualified DVBM. The confirmed
boot qualified on its first attempt. The original A and recovery digests
and the paired client identity matched. This check measured readiness and
profile restoration only. Frame rate and latency were not benchmarked again.

## Slot qualification on RM10

The first RC2 trial missed the negative control timing window. It used
the standard worker and successfully retried when requested. KVMD /info
then blocked on uStreamer --features and --version while DVBM owned
the camera. The unmodified health check rejected the trial. Rebooting
returned to A. The signed 6.1 FIT and saved full boot partition matched
the originals. Different FIT sizes leave unused bytes after the smaller
FIT in the shared partition.

RC2.1 skips the capture lock for those two standalone metadata queries
only. A missed synthetic marker deadline can trigger two fresh pairs of
proofs. Failed identity or content checks still disarm early capture.
The corrected B trial passed the standard automatic health check, including
KVMD /info with an active DVBM session. Completed-frame capture and
re-arming DVBM also worked. The 25-second hardware runs had 1,316 and
1,319 measured frames at 60 and 40 Mbps targets. Both were quiet HDMI
captures. Early encode started on all measured frames. No prefix was
large enough to be sent before frame completion in those windows.

## RC2.2 changes

RC2.2 keeps the RC2.1 FIT, target bitrate limits and HID settings.
Its startup probe requests finer timer precision on the synthetic observer
thread only. A near miss in progress sampling, a missed repair deadline
or the isolated 0x7fff transition at end of frame invalidates the pair.
Run both controls again, with at most three attempts. None of these
exceptions constitutes a pass. The 30-transition threshold,
1280-line minimum, no-overrun requirement and all identity and comparison
checks remain in effect for the accepted pair.

A real RC2.1 session reported ST_ENC bit 20 after a gap. RC2.2 discards
such a job and uses completed frames. Only that specific late-frame case
can trigger one automatic requalification per supervisor lifetime, after
15 consecutive seconds without a lease. The normal capture lock still
wins. Reconnects reset the idle timer. This is recovery, and does not
establish that the underlying scheduling fault is eliminated.

Use **System → Moonlight** after configuring the LAN binding via SSH.
The page displays the preferred and ready modes, connection state, reported
HDMI colorimetry and HEVC sampling. Power controls also change autostart.
Recheck DVBM requests a fresh full qualification after fallback. Disconnect
the viewer and close web KVM before switching. The existing web-only system
API requires authentication and checks JSON origin. Only five fixed actions
are available. Pairing and binding changes stay on SSH.

When B is already confirmed, installing directly from B replaces A. To
retain signed A, boot and confirm A before installing a new B. Verify both
image hashes, recovery and pairing identity after an update.

The local RC2.2 trial on RM10 confirmed B and qualified DVBM on both
the initial boot and one subsequent reboot. The accepted pairs on both
boots recorded 44 transitions per positive phase. Seven full qualifications
passed in total, including two that rejected a boundary read and repeated
both controls. The web API refused changes while viewing and successfully
re-armed after a controlled idle stop of the ISP service. The original A,
recovery and client identity hashes matched after the trial.

Two independent HDMI sessions at 2304×1440, 59.94 Hz and a 60 Mbps target
decoded 6868 and 6269 frames with zero decoder errors. The
capture worker counted 4 and 3 skipped frames.
This is short-run evidence only. The late-frame fault was not deliberately
injected. The connector reported sRGB. The HEVC format description omitted
primaries, transfer and matrix in both capture modes. On this Mac the
decoder returned 420v with BT.709 tags. These tags do not establish the
actual matrix or range of the HDMI conversion. No live chart was sampled.

## Installed service

The squashfs contains no pairing identities, saved addresses or activation
marker. Work from a direct SSH session from the private IPv4 client.
On an existing 6.1 RAM deployment, the optional `migrate-rc2.py save`
runs on the RM10 itself while slot A is confirmed and the viewer is idle.
It checks that the LAN endpoints match the running server, copies its three
identity files to a new private home under `/userdata/system/rm10-hevc`,
checks the copies and selects DVBM. It refuses an existing configuration.
State on userdata is shared by slots. Reverting to A will retain these
files, but A has no installed RC2 autostart service.

On RC2 use `/usr/libexec/rm10/hevc/moonlight` as root. The first `start`
without migration selects normal mode and pins the SSH client's address.
Only use `start` from the intended client. The address must be updated
from that client after a DHCP address change. Use a terminal for `pin`.
The server and input bridge start on every boot once opted in. The
persistent identity is outside the volatile per-session data. A power
cycle clears the latter. There is no eight-hour expiration on RC2.

| Command | Effect |
|---|---|
| `status` | Report opt-in, requested and ready modes, lease and units |
| `mode dvbm` | Requalify the hardware and arm early capture |
| `mode normal` | Restore completed-frame uStreamer capture |
| `stop` | Stop the server and disable autostart, keeping the identity |

Change modes while disconnected. The controller refuses a change with a
lease present. The systemd manager qualifies variants 68 and 27 from live
hardware before enabling DVBM. An exclusive lock on the immutable capture
executable coordinates the web worker with the ISP. The existing web
stream takes priority at acquisition. While a DVBM client owns HDMI, a new
web video request waits for release. The normal path uses a shared lock.
KVMD stays running for HID. In automatic privacy mode the HDMI daemon also
recognizes the live socket associated with the current Moonlight lease.

The live path accepts 1920×1080, 1920×1200, 2304×1440 and 2560×1440 at
59.94/60 Hz with the matching kernel and workers. Ultrawide stays on
completed frames. Unsupported timing, busy devices and rejected counters
disarm early capture. A backend failure requests a standard video stream on
the HID connection. The client may need to reconnect on a timeout.

The post-RC2.10.1 supervisor defers one full proof pair on a busy startup.
During streaming it allows one recovery per supervisor lifetime for a
late-frame exit (75), a confirmed pre-start refusal (76), or capture
ownership lost before route selection. It waits for 15 seconds without
a lease, checks the capture lock, then repeats both controls. A new lease
resets the idle interval. A failed proof, unknown encoder error or repeated
failure leaves completed frames active. After clearing the cause, use
**Recheck DVBM** while disconnected. This cannot recover a kernel hang.
Review `journalctl -b -u rm10-isp` and `journalctl -b -k` together
and verify mode, HDMI and release after disconnect. Confirm an IDR on
reconnection, HEVC target rate, server identity, USB HID, web access and
a normal-mode round trip before leaving the board unattended.

### Reusable MPP resources

Only the installed live session binds a fixed DMA-BUF and one submission
thread. The input descriptor stays open until shutdown. Each MPP call
takes its own reference and joins its submission before the next frame.
The synchronous API and the lab and fallback paths retain their original
ownership. Test with the pinned MPP headers on ARM64 Linux.

```sh
gcc -O2 -Wall -Wextra -Werror -ffunction-sections -fdata-sections \
  -Wl,--gc-sections -pthread -I"$MPP_SRC/inc" test-fixed-dma.c -o /tmp/testfixed
/tmp/testfixed
python3 -B -m unittest discover
```

The C test stubs MPP and validates thread reuse, ordering, error propagation
and lifetime. It does not exercise the hardware. For an installed numeric
trace, a root-created `/run/rm10-moonlight/measure` enables a single
`session.rows` trace in RAM with a 12 MiB cap. Keep this disabled for
long runs. Enable `state/live-timing` only for the short network trace.
Remove the markers and timing files after collecting the counters.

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
