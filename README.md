<p align="center"><img src="docs/images/logo.png" width="112" height="112" alt="Rackside logo: a rack unit with an amber prompt and a green power light"></p>

<h1 align="center">Rackside OS</h1>

<p align="center"><b>Your KVM. Your rack. No cloud.</b><br>
New software for the GL.iNet Comet Pro (GL-RM10) that keeps it private, simple and yours.</p>

<p align="center"><a href="https://rackside-kvm.github.io/">Website</a> · <a href="https://rackside-kvm.github.io/pt/">Em português</a> · <a href="https://rackside-kvm.github.io/docs/">Guides</a> · <a href="docs/user/install.md">Install</a> · <a href="docs/user/recovery.md">Help, it does not start</a></p>

<p align="center"><img src="docs/images/front-screen.png" width="456" height="180" alt="The device's front screen with Rackside OS: the time, Wi-Fi, temperature, the address and the HDMI input"></p>

> **In development.** It runs every day on a test unit and installs through the device's own recovery
> mode. Try it if you are comfortable replacing a device's firmware: going back to the original is
> always possible.

## Prizma and RM10 streaming in this fork

This branch adds the [Moonlight host for RM10](src/moonlight/README.md) and two Prizma clients. Start with the client guide for your platform.

- [Prizma 0.25 for macOS](src/rackside-native/README.md) opens a searchable sidebar of saved connections. Pin favorites and keep separate video and audio settings for each RM10 and network profile.
- [Prizma 0.6.1 for iPhone and iPad](src/prizma-ios/README.md) opens your saved connections, imports existing pairings and supports touch, trackpad controls, an on-screen keyboard and HDMI audio.
- [RM10 6.12 HEVC RC2.10.1 LAN](research/rm10-612/SLOT.md) fixes front-panel display corruption, shows Moonlight status and accepts pairing PINs on the touchscreen. [HDMI control](research/rm10-612/SLOT.md#board-control) is opt-in and shared by paired clients on the allowed network.

MetalFX scales the decoded video locally up to 3840 × 2160, preserving the HDMI aspect ratio. The [Linux 6.12 experiments](research/rm10-612/VEPU511-SCHEDULING.md) cover DVBM startup and encoder scheduling. Experimental kernel patches and research utilities are separate from the standard installation instructions below.

## What is this?

The Comet Pro is a **KVM over IP**: a small box that plugs into a computer like a monitor and a keyboard
would, and lets you use that computer from a web browser. Because it works before the operating system
starts, you can fix a server that does not boot, change its BIOS settings or install a new system
without walking to it.

Rackside OS is a replacement for the software the box comes with. It keeps everything the box is good
at and takes away what you did not ask for.

## Why switch?

- **Nothing phones home.** No vendor account, no cloud tunnel, no remote terminal, and SSH stays off
  until you add your key and turn it on. Outside your
  network it reaches only the time servers, the daily update check (which you can turn off) and, as
  PiKVM does, Google's STUN server, which tells it its public address for the video.
- **The full PiKVM in your browser.** The screen of the other computer, up to 4K, with keyboard, mouse
  and virtual USB drives, from the well-known open-source [PiKVM](https://pikvm.org) project.
- **A front screen that helps.** The time, the network, Wi-Fi setup right on the screen or from your
  phone with a QR code, and the HDMI input with a live preview. In English and Portuguese.
- **Updates that cannot strand you.** The device keeps two copies of the system. A new version starts
  once as a trial and stays only if it works; if not, the device goes back by itself and tells you.
- **Signed, never locked.** Every release is signed. The device shows whether a file comes from the
  project, and still lets you install your own after a warning: it is your device.
- **Always reversible.** The device's U-Boot and its factory recovery mode never change, so GL.iNet's
  own recovery always puts the original firmware back.

## How do I install it?

With one command, from the firmware the device comes with. You need the device on GL.iNet's firmware,
online, and a computer on the same network:

```sh
ssh -t root@<device address> 'curl -fsSLo /tmp/install.sh https://rackside-kvm.github.io/install.sh && sh /tmp/install.sh'
```

The password is the one of GL.iNet's web page. The installer checks the newest
[release](https://github.com/Rackside-KVM/Rackside-RM10/releases)'s signature, asks you to confirm,
installs it and restarts; the front screen then shows a code to create your password.

The [install guide](docs/user/install.md) has every detail. After that, updates come from the device
itself, on the web page or the front screen ([Update](docs/user/update.md)).

## Questions

**Can I go back to the original firmware?** Yes, through GL.iNet's own recovery mode and GL.iNet's
firmware file ([Recovery](docs/user/recovery.md)).

**Does it need the internet?** No. It works on your local network. When it has internet, it goes
online for the time, to look for updates (which you can turn off), and to ask Google's STUN server its
public address for the video, as PiKVM does.

**Do my settings carry over from the original firmware?** No. It starts fresh, like after a factory
reset.

**What if an update goes wrong?** The device goes back to the version before on its own. If it does not
start at all, GL.iNet's recovery puts its firmware back and you install again ([Recovery](docs/user/recovery.md)).

**Is it free?** Free to use, at home or at work. The source is open to read, change and build; the
licence only forbids selling it or making a competing product from it (see [Licence](#licence)).

## For the technically curious

What changed compared with the factory firmware, part by part, and how each was done:
[docs/dev/README.md](docs/dev/README.md#what-changed-compared-with-the-factory-firmware-and-how), in depth in
[docs/dev/changes.md](docs/dev/changes.md).

- **Built from source**, in containers from pinned versions, so the same commit gives the same image:
  our own Linux kernel for the Rockchip RV1126B, PiKVM's `kvmd`, Janus for H.264 in the browser,
  Buildroot for the rest.
- **Hardware video encoding** on Rockchip's open MPP library: 4K at 30 frames per second, 20 Mbps, with
  11% of the CPU. The hardware is HDMI 1.4, so 4K30 is the ceiling on capture and on the loop-out.
- **Extra pages** in the web interface: Wi-Fi and network, privacy and ports,
  and System (firmware, time servers, logs, restart, factory reset).
- **Trust**: each release has a manifest (version, build, SHA-256) with a post-quantum signature
  (ML-DSA-65, NIST FIPS 204), checked against the project key built into the system. Details in
  [SECURITY.md](SECURITY.md).
- **Install path**: a shell installer run over SSH on GL.iNet's firmware
  ([scripts/installer](scripts/installer)) checks the release's signature, puts the system image in a
  slot on the data partition and writes our `boot` partition; nothing of the vendor's is shipped. See
  [docs/dev/system.md](docs/dev/system.md).

### Building it

A build needs nothing from the vendor image: every package comes from its public source, the Wi-Fi
chip's firmware as Radxa publishes it, and the screens U-Boot shows while the reset button is held are
our own.

```sh
scripts/build-os.sh            # the OS image, with Buildroot
```

[CONTRIBUTING.md](CONTRIBUTING.md) covers the layout, the build, tests, commits and releases. The
engineering notes are in [docs/dev](docs/dev/README.md).

| Folder | What is in it |
| :--- | :--- |
| [os](os) | The OS definition: Buildroot external tree with the board, configuration and packages |
| [src](src) | Our programs: the front screen app, the extras service and pages, the HDMI splitter controller |
| [patches](patches) | Our changes to upstream projects (kernel, PiKVM, ustreamer, Janus, Buildroot) |
| [config](config) | The brand, the vendor image we start from, the OEM file list, the release public key |
| [scripts](scripts) | Build, OEM extraction, the installer, release signing |
| [docs](docs) | Owner guides (docs/user) and engineering notes (docs/dev) |
| [transition](transition) | Phase 1: the vendor firmware with the cloud removed, built from the vendor image |
| [research](research) | Records of experiments on the device |

## Licence

Our own code is source-available under [PolyForm Shield 1.0.0](LICENSES/LicenseRef-PolyForm-Shield-1.0.0.md): use
it for anything, at home or in your company, change it and share it, but do not sell it or build a
competing product or service with it. Our changes to PiKVM, the Linux kernel, Janus and Buildroot keep
their GPL licences. [LICENSE.md](LICENSE.md) has the full map, file by file in [REUSE.toml](REUSE.toml).

Each release also publishes the source of every open-source package in the image, with its licence
(Buildroot's legal-info), as the GPL asks.

## Credits

`kvmd` and `ustreamer` come from PiKVM under GPL-3.0; the Linux kernel and Buildroot are GPL-2.0. The
kernel uses Rockchip's drivers, the Wi-Fi driver and the chip's firmware come from AICSemi (as packaged
by Radxa), and the board support is credited to GL.iNet and Rockchip. Rackside OS is an independent project,
not affiliated with GL.iNet or PiKVM; product names are trademarks of their owners.
