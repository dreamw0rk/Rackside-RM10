<p align="center">
  <img src="docs/prizma/images/prizma.png" width="92" alt="">
</p>
<h1 align="center">Prizma</h1>
<p align="center">
  <strong>Native KVM clients for Mac, iPhone and iPad</strong><br>
  View and control a computer over your local network through a GL.iNet Comet Pro (GL-RM10).<br>
  <a href="docs/prizma/first-install.md"><strong>New RM10?</strong> Check board support first</a> · No public Prizma OS installer yet.
</p>
<p align="center">
  <a href="https://github.com/dreamw0rk/Rackside-RM10/releases/download/prizma-0.41/Prizma-Daily-0.41.zip"><strong>Download for Mac</strong></a> &nbsp; · &nbsp;
  <a href="https://github.com/dreamw0rk/Rackside-RM10/releases/download/prizma-0.41/Prizma-Mobile-0.7.0-Xcode.zip"><strong>iOS project for Xcode</strong></a> &nbsp; · &nbsp;
  <a href="docs/prizma/README.md">Setup</a> &nbsp; · &nbsp;
  <a href="README.ru.md">Русский</a>
</p>

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/prizma/images/prizma-dark.webp">
  <img width="100%" src="docs/prizma/images/prizma-light.webp" alt="Prizma shows saved computers on Mac and video settings for the same RM10 on iPhone">
</picture>

<p align="center">
  <sub>AppKit and UIKit previews with sample connections · Russian interface · <a href="docs/prizma/images/prizma-light.webp">Light</a> / <a href="docs/prizma/images/prizma-dark.webp">Dark</a></sub>
</p>

## Before you connect

You need an [already configured GL-RM10](docs/prizma/first-install.md) running a compatible Moonlight host with **RM10 HDMI** and pairing enabled. Connect the target computer to the RM10 over HDMI for video and USB for input. These downloads contain Apple clients only. The Rackside OS installer does not set up Prizma OS or Prizma Stream.

| Client | Requirements | What you get |
| :--- | :--- | :--- |
| [Prizma Daily 0.41 · build 46](src/rackside-native/README.md) | Apple Silicon, macOS 27+ | Mac app with a local ad hoc signature, without Apple notarization |
| [Prizma Mobile 0.7.0 · build 14](src/prizma-ios/README.md) | iOS or iPadOS 17+, hardware HEVC | Xcode project with arm64 dependencies. Sign with your own team to install |

[Release notes](https://github.com/dreamw0rk/Rackside-RM10/releases/tag/prizma-0.41) · [SHA-256 checksums](https://github.com/dreamw0rk/Rackside-RM10/releases/download/prizma-0.41/SHA256SUMS) · [Build from source](docs/prizma/README.md#build-from-source) · [Test results](docs/prizma/checks.md)

## Your first session

1. **Save the RM10.** Choose **+** and enter its private IPv4 address. On Mac, use **⌘N** to add a computer and **⌘F** to find it later.
2. **Pair once.** Choose **Подключиться** (Connect), confirm **Продолжить** (Continue), then enter the four-digit PIN on the RM10 within 45 seconds. Each client keeps its own pairing.
3. **Start in view mode.** On Mac, enable **Только просмотр** before connecting. On iPhone and iPad, viewing is the default. Choose **Включить ввод** when you want to control the computer.

Once paired, **Проверить** checks the saved connection without starting video. The monitor illustration is drawn locally. It never shows a live desktop preview.

## Choose how to work

**On Mac**, pin frequent connections and keep separate profiles for home, VPN and an external display. Use **⌘P** for commands or **⌘D** to disconnect. [Video settings](docs/prizma/images/options.webp) include a playback mode that catches up after stalls. The optional fast pointer moves only when Prizma can identify the arrow and cover its old position.

**On iPhone and iPad**, start from a [favorite computer](docs/prizma/images/mobile-light.webp). Switch between trackpad and direct touch, zoom up to 6× or use the on-screen PC keyboard. With a supported external display, the device can serve as a trackpad while video moves to the monitor.

**Video** uses HEVC, VideoToolbox and Metal. Start at 60 fps. A 1080p120 signal, a compatible capture mode and a high refresh rate display are needed for 120 fps. The optional 4:2:2 layer can improve colored text on supported hosts. See the [setup guide](docs/prizma/README.md) for limits.

### Optional MCP access on Mac

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/prizma/images/mcp-dark.webp">
  <img align="right" width="320" src="docs/prizma/images/mcp-light.webp" alt="Prizma MCP settings with access turned off">
</picture>

Agent access starts **off**. Prizma bundles a local stdio server for clients such as Codex and Claude Code. Copying a setup command leaves the client configuration untouched.

You approve **view** or **control** for one session at a time. Check the code and the selected computer. A frame can include the entire HDMI desktop, including windows outside Citrix. Your client may send it to its provider.

Access pauses when Prizma loses focus and expires after five minutes. Press **Esc** in Prizma to stop it immediately.

[Setup and permissions](docs/prizma/mcp.md) · [Справка MCP](src/rackside-native/agent/README.md)

<br clear="all">

## About this fork

Prizma lives in a fork of [Rackside OS](https://github.com/Rackside-KVM/Rackside-RM10). The [original firmware overview](RACKSIDE.md) covers the device OS, installation, recovery and credits. The [experimental host notes](research/rm10-612/SLOT.md) describe the separate RM10 streaming work. Installing an Apple app does not enable that service on stock firmware.

[Mac source](src/rackside-native) · [Mobile source](src/prizma-ios) · [Device panel](src/prizma-admin) · [Earlier host prototype](src/moonlight) · [Hardware research](RM10.md) · [Contributing](CONTRIBUTING.md)

The Apple clients use GPL-3.0-or-later. The Prizma Admin panel and its Python bridge use AGPL-3.0-or-later. Other parts of the fork have separate terms. See the [license map](LICENSE.md) and [file-level declarations](REUSE.toml).
