# Engineering overview

How Rackside OS differs from the vendor firmware, part by part. The owner-facing summary is the
[README](../../README.md); the notes below go deeper.

| Note | About |
| :--- | :--- |
| [RM10.md](../../RM10.md) | Local Moonlight branch, installed RC2.4, lab results and next steps (Russian) |
| [changes.md](changes.md) | What changed from the factory firmware, part by part, in depth |
| [roadmap.md](roadmap.md) | Phases, what is done and what is next |
| [system.md](system.md) | The OS: Buildroot, boot, the two system copies, updates, measurements |
| [kernel.md](kernel.md) | Our kernel and how it was compared with the vendor's |
| [front-screen.md](front-screen.md) | The front touchscreen app |
| [phase4.md](phase4.md) | The extras service and pages (network, privacy, system, updates) |
| [serial-console.md](serial-console.md) | The opt-in serial console over USB |
| [releases.md](releases.md) | Versions, release signing and updates |
| [parity.md](parity.md) | Feature parity with the vendor firmware |
| [removed.md](removed.md) | What the transition image removes, with the reason for each |
| [device-tests.md](device-tests.md) | Tests that need the device in hand |

## What changed compared with the factory firmware, and how

Rackside OS replaces everything above the bootloader. The table is the whole picture; the deep dive,
[changes.md](changes.md), says how each part was done and checked.

| Part | Factory firmware (GL.iNet `rm10-1.10.x`) | Rackside OS | How |
| :--- | :--- | :--- | :--- |
| Build | Buildroot 2024.02 image with closed programs | Buildroot 2026.02.3, every package from its public source | `scripts/build-os.sh`; each release carries the sources and licences (legal-info) |
| Bootloader and recovery | GL.iNet's U-Boot and its recovery mode | Unchanged and never written | Only the pictures U-Boot shows come from our `boot` partition (`os/board/rm10/uboot-screens`) |
| Kernel | GL.iNet's fork (its published source is not the kernel the device runs) | Rockchip's public kernel, `develop-6.1`, with 9 patches | [Kernel](#kernel), [kernel.md](kernel.md) |
| HDMI capture driver | GL.iNet's rewrite of the LT6911 driver | Rockchip's open driver for the chip, patched | Patch `0005`, [kernel.md](kernel.md) |
| Init and network | BusyBox init scripts, GL.iNet's `repeater` and `gl-hw-info` | systemd, `systemd-networkd`, `systemd-resolved`, `wpa_supplicant` | [system.md](system.md) |
| Wi-Fi driver | Old copy of the AIC8800 driver, tied to `gl-hw-info` | The chip maker's public driver | [Wi-Fi](#wi-fi) |
| Cloud | GoodCloud agent, AstroWarp tunnel, P2P daemon, remote root shell through GL.iNet's servers (`rtty`), factory tests that post the MAC and IP to an outside webhook | None of it | Not built at all; the only outgoing connections are listed in [SECURITY.md](../../SECURITY.md) |
| Web interface | Closed `glweb` | PiKVM's own web interface, with small patches, plus our pages: network, privacy and ports, system | `patches/kvmd`, `src/rm10-extras`, [phase4.md](phase4.md), [parity.md](parity.md) |
| Front screen | Closed `gl_kvm_gui` | Our app in C with LVGL, in English and Portuguese | `src/rm10-screen`, [front-screen.md](front-screen.md) |
| WebRTC | Closed `gl-pion` | Janus, as on PiKVM | [parity.md](parity.md#janus-or-gl-pion) |
| Video encoding | Closed Rockit library (`rkipc`) | Rockchip's open MPP library, inside PiKVM's `ustreamer` | [Video](#video) |
| HDMI splitter | Closed `lt86102sxe_setup`, stuck at 1080p after every start | Our `lt86102d` | [HDMI splitter controller](#hdmi-splitter-controller) |
| Updates | GL.iNet's update page, which accepts only files GL.iNet signed | Two system copies, a new one boots once as a trial and stays only if it comes up; releases signed with ML-DSA-65, unsigned files install after a warning | [system.md](system.md), [releases.md](releases.md) |
| Install | Not applicable | A script run over SSH on GL.iNet's firmware checks the signature and writes the system and the `boot` partition | `scripts/installer`, [docs/user/install.md](../user/install.md) |
| SSH | dropbear, root with the admin password | OpenSSH, keys only, off until the owner adds a key and turns it on (web page or front screen behind its PIN) | `helpers/port-apply ssh`, [phase4.md](phase4.md) |
| Serial console over USB | Not offered | Off by default, opt-in, needs a root password | [serial-console.md](serial-console.md) |
| Name and credits | GL.iNet's branding | The system's name from `config/brand.env`; PiKVM credited with its logo and links on the start page and login, its copyright and licence on the Open source page | `os/board/rm10/web_brand.py`, `credits.py` |

Still closed, and named on the website: the AIC8800 chip's firmware (as Radxa publishes it, loaded by
Linux at start), the LT6911C capture chip's firmware (in the chip's own flash, never touched) and the
bootloader. The source repository holds none of the vendor's files.

### Transition image (phase 1, history)

Before the own system, a transition image kept GL.iNet's system and removed only the cloud, the factory
tests, Rockchip's sample programs and code execution from the writable area. What it removed and why is
in [removed.md](removed.md), with exact paths in [transition/remove.txt](../../transition/remove.txt).

### Kernel

Built from `rockchip-linux/kernel`, branch `develop-6.1` (6.1.172), with the patches in
[patches/kernel](../../patches/kernel). The vendor's published kernel source turned out not to be the kernel
the device runs, so we compared the two symbol by symbol; see [kernel.md](kernel.md).

| Patch | Origin | What it does |
| :--- | :--- | :--- |
| `0001` | Vendor fork, reviewed | RM10 board: device trees, defconfig, voltage limits and pins |
| `0002` | Vendor fork, reviewed | Kernel side of the HDMI splitter (power, cable detect) |
| `0003` | PiKVM (Maxim Devaev), unchanged | USB gadget: keyboard and mouse wake the computer. We first used GL.iNet's trimmed copy, which carried no author; it is now his original patch |
| `0004` | Ours | `gpio-regulator`: a regulator with only an enable GPIO failed and took the HDMI chip down |
| `0005` | Ours | Rockchip's open LT6911C driver on the RM10: up to 3840x2160, power supplies, reads the HDMI receiver (the stock driver measured the wrong block), picks up a signal already present at boot |
| `0006`, `0007` | PiKVM's kernel, unchanged | Virtual media: separate flash and CD-ROM identification (needed by `kvmd-otg`), DVD for images larger than a CD |
| `0008` | Ours | Front screen touch (Solomon SPD2010): a short driver that only reads touches, following the I2C protocol of GL.iNet's GPL driver without its firmware loading and test modes |
| `0009` | Ours | Front screen panel reset declared active low, as the hardware is (GL.iNet inverted it in its own driver) |

The vendor's rewrite of the capture chip driver and an unused HDMI chip driver are no longer included.
Also removed: the cloud identity tokens in the device tree, and `/dev/crypto`, which the vendor kernel
leaves writable by every user and nothing uses.

### HDMI splitter controller

The vendor's closed `lt86102sxe_setup` decided "not 4K" at every start because of a state bug, so the
computer was offered 1080p until someone unplugged and replugged the cable. We recorded its I2C traffic,
worked out the protocol and wrote
[`lt86102d`](../../src/lt86102d/lt86102d.c), a small replacement with its source published:

- The computer gets the capture chip's own EDID. 4K30 stays when there is no monitor on the loop-out or
  the monitor accepts 4K30; otherwise the EDID is limited to 1080p so the monitor always gets a picture.
- The EDID is rewritten only when it changes, so the computer's screen does not blink for nothing.
- Same receiver equaliser tuning and output switching as the vendor program, without its race between
  threads.
- Keeps the interface the KVM services use: privacy signals (`SIGUSR1`, `SIGUSR2`) and the `hdmi_out`
  status.

It starts in 4K30 with no replugging. Rackside OS runs it as a systemd service; the phase 1 image shipped
it under the old program's name so GL.iNet's scripts kept finding it.

### Wi-Fi

The vendor's AIC8800 driver is an older copy of the chip maker's public driver plus one change: reading
the MAC address from a file created by its `gl-hw-info` module. We use the public driver (same version
6.4.3.0, newer revision) with a one-line build fix, and a boot script that reads the MAC from the
factory partition. Neither `gl-hw-info` nor the vendor's network manager (`repeater`) is in the image:
the extras keep the Wi-Fi networks, and the device tree has no `gl_hw` node or token nodes.

### Video

[patches/ustreamer](../../patches/ustreamer) adds to PiKVM's `ustreamer`: H.264 encoding through Rockchip's
open MPP library (the vendor uses the closed Rockit library), NV12 capture, and reading the resolution
from the capture chip's subdevice; while there is no signal, H.264 viewers get its "no signal" frame
too. Measured on the device: 4K30 at 20 Mbps, valid H.264, 11% of the CPU.

### PiKVM

[patches/kvmd](../../patches/kvmd) holds small patches to run the original `pikvm/kvmd` on the Comet; each one is listed in
[patches/README.md](../../patches/README.md).
