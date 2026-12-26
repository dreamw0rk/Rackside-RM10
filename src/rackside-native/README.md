# Prizma for Apple Silicon

[Native 0.3 on live HDMI](PACING.md) · [Native 0.2 benchmark and validation](METAL.md) · [Native 0.1 direct UDP and pointer latency](DIRECT.md)

## Prizma 0.33 (35) · Mac presentation under load

Before connecting, choose **Prizma → Показ кадров → Резервный буфер · 60/120 FPS**. This preference is saved per profile. In a 120 FPS session with a 120 FPS display limit, the renderer tracks repeated waits for a drawable. It opens a third slot temporarily and returns to two when waits subside, the presentation feedback stays late or the window expires. It still keeps only the latest decoded frame. The 60 FPS policy and the separate immediate mode are unchanged.

Run the standalone test in `tests/drawable.c` with address and undefined-behavior sanitizers. The optional `tests/rgb444.py` fixture evaluates real Metal output from synthetic RGB3 and version-3 suffixes. An accepted V4L2 TRY request is insufficient for a live RGB stream.

## Prizma 0.32 (34) · Adaptive 4:2:2

Open **Изображение → Уточнение текста 4:2:2** before connecting. The option is off by default and stored with the selected connection and network profile. A change to the server request during a session is pending until the next connection. Use **Переподключиться** in the session strip to apply it. Turning the option off immediately stops local compositing. Input is never enabled by the colour setting.

The primary stream remains HEVC 4:2:0. A compatible Prizma OS 2Q.18 hw18 rev 3 server adds colour on stable tiles in fhd120 or qft60 at a target of at least 25 Mbit/s. Use **Пиксель в пиксель · 1:1** for a direct comparison. The menu and **⌘I** show the measured state. Only a displayed frame with at least one accepted tile counts as enhanced. Older firmware and DVBM continue to display the base.

## Prizma 0.31 (33) · Prizma OS 2Q.18 rev 2

The Mac app combines HDMI video, keyboard and pointer control, local text selection with OCR, and the owner panel. The client can request up to 150 Mbit/s. On the tested RM10, the fast profile is 1920 × 1080 at 120 Hz. For 2304 × 1440 use 60 Hz (QFT) or 59.94 Hz (DVBM). Selecting 120 FPS in Auto requests 1080p120. An explicit wide mode keeps 60 FPS on the wire. Display refresh and HDMI timing are separate.

The default video path is SDR BT.709 video-range HEVC 4:2:0. The older RGB, detail, audio and stock board sections below describe experiments and earlier builds. Their presence in this document does not indicate support on hw18. A changed server certificate requires a fresh pairing after checking device identity. The client sends no synthetic wake-up mouse movement.

The streaming core is moonlight-common-c at revision 268247a0165e806bfd842b4adb2442b269213e04 with its pinned ENet and nanors submodules. The client uses local IPv4, mutually authenticated HTTPS and the pinned server leaf. The host must be idle.

The main decoder requests hardware VideoToolbox, passes NV12 via CoreVideo textures to Metal and keeps only the latest pending picture. The common four-byte Annex B slice layout is repacked in place after fragment assembly. Three-byte prefixes and discontinuous slices have a separate conversion path. Native 0.2 compares decoded blocks on the GPU and reconstructs chroma while rendering. Both VideoToolbox surfaces remain GPU inputs. The default shader uses a vertex-only prepass with no rasterization. A compute pipeline and the CPU reference are fallbacks. See the shared [Adaptive 4:2:2 adapter](../../research/rm10-612/dual422/enhanced/RM10Color.h). A delayed residual is only applied to matching 64 × 32 blocks of consecutive frames. Generation mismatch, missing detail or a malformed grid leaves the base picture available.

### SDR and detail regression

Run `python3 -IB tests/sdr.py` on Apple Silicon with Xcode, NumPy and FFmpeg (libx265 and ffprobe). Add `--stream ../../../Prizma-Stream` to test the Rust worker, HEVC suffix, actual RM10Color decoder and Metal compositor together. The optional `--charts /path/to/output` exports the synthetic 1:1 PNGs and measured samples. The test runs offscreen without a board or user profile. It does not enable colour refinement on the device.

## Previous builds and lab notes

## Prizma 0.30 for Mac

Prizma OS profiles now request 10, 25, 60, 100 or 150 Mbit/s. Custom settings also allow 80 and 120. Legacy systems retain the previous 60 Mbit/s ceiling. The active device and its session regulator can limit the actual encoder rate independently. **⌘J** opens the quick controls. A target change affects on-device negotiation at the next session. The explicit reconnect button reopens the current video without changing the HDMI signal and leaves input disabled until **⌘K**. The local sharpness and presentation limit update immediately.

**⌘G** toggles a 2× Metal lens. Move to the middle of the top edge in full screen to reveal the panel. Configure favorite remote key combinations in **Ввод → Избранные сочетания**. If the Mac wakes from sleep with recovery enabled, the countdown and subsequent connection remain local until the transport has recovered.

The 150 Mbit/s service update for 2Q.16 runs in RAM. Test with `bash tests/session-tools.sh`, `bash tests/device.sh`, `bash tests/text_capture.sh` and `bash tests/ui.sh` using the build environment described below. All four are offline tests.

## Prizma 0.28 for Mac

**⇧⌘V** types Mac text through HID. The dialog can enable immediate single-line **⌘V** for the current profile. Multiline text still requires confirmation. **⌘L** requests the configured remote language switch. Under **Ввод → Раскладка ПК**, set the expected EN/RU language without sending keys, choose one of four shortcuts and optionally follow input source changes on the Mac. There is no keyboard layout feedback from HDMI.

**⇧⌘C** pauses input and selects visible text from the next decoded frame. Recognition uses local Vision on the selected pixels. Review the result and press **⌘↩** to copy, or hold **⌥** on mouse-up for direct copy. **Esc** cancels. There is no host clipboard polling, desktop service, or new network transport.

## Prizma 0.27 for Mac

**Устройство** or **⇧⌘U** opens device management in the active window. The video connection stays open while forwarding is suspended. Return to resume a previously enabled input channel. Reconnection still requires explicit opt-in. **Prizma OS** and **Штатная** select a local pairing for the address. They never change the boot system. The client reads an existing 2Q.16 test identity in place and uses separate storage for new OS identities.

The management view needs Python 3 on the Mac. Build with a sibling `Prizma-Web/admin` checkout, or point `PRIZMA_ADMIN_SRC` at its admin directory. The parent must include the Web project's LICENSE. Only the runtime and web assets are staged. A matching Prizma Admin 0.31 device profile can be used directly. Choose **Настроить SSH…** to verify a private key and known_hosts file before storing their paths for this address. Closing the view shuts down its loopback server, including browser sessions.

## Prizma 0.25 for Mac

The **Подключения** sidebar opens with the main window. Use **⌘N** to save a private IPv4 address offline and **⌘F** to filter by name or address. Clicking a row starts a connection. Click **ⓘ** to load its settings without opening a session. The star pins a favorite. Use the pencil or the context menu to change the name or address or remove an entry. Removing a row leaves pairing files intact. A different IP needs its own pairing.

The first launch imports addresses from existing profiles, legacy preferences and pairing directories. A successful manual connection adds the address automatically. Favorites and other saved entries are shown separately, with successful connections promoted within their group. The sidebar uses the [iOS address book](../prizma-ios/Connections.m) with local storage on each device.

An explicit selection keeps the same destination when the automatic profile changes. Each host has separate HDMI mode, frame rate, bitrate, chroma and audio settings for **Дома**, **VPN** and **Внешний монитор**. Keyboard and monitor preferences still follow the profile. Typing a different IP leaves the explicit selection. No board requests or video sessions are started by loading the list.

The build uses [the shared artwork](../prizma-ios/Assets.xcassets/AppIcon.appiconset/Prizma.png) to render a native 10-image macOS icon set. Keep both source directories together. Run `bash tests/ui.sh` after building to exercise the address book, the sidebar, profile changes and simulated recovery in an isolated defaults suite.

## Prizma 0.24 for Mac

With RC2.10, the first pairing request shows the client address and a keypad on the RM10 panel. In Prizma, choose **Продолжить** first, then enter the four digits on the panel within 45 seconds. Existing profiles retain their pinned server certificate. The optional [board control service](../../research/rm10-612/SLOT.md#board-control) accepts requests from paired clients.

## Prizma 0.23 for Mac

In Prizma 0.23, **Изображение → MetalFX · Авто Retina / 4K** adapts the scaler to the actual video area in display pixels. This is the default for profiles without a saved choice. Existing choices, including 1:1 and fit, are preserved. **MetalFX · До 4K** requests the largest aspect-preserving intermediate even in a smaller window. The limit is 3840 × 2160 and 2× per axis. A 2304 × 1440 source reaches 3456 × 2160. A 1920 × 1080 source reaches 3840 × 2160. Both modes scale after chroma reconstruction, without changing the desktop or network bitrate. A smaller window may need no upscaling in automatic mode. The menu shows the output dimensions and whether the spatial scaler is active.

The **Изображение** menu also stores local contrast strength and edge-aware chroma reconstruction per profile. Pixel Perfect aligns the view with backing pixels when the whole frame fits and falls back to fit in smaller windows. MetalFX uses private BGRA8 textures on the same command queue and a final pass into a framebuffer-only drawable. The scaler is reused until the grid changes, up to 2× in each dimension. In automatic mode, live resizing and downscaling use the normal fit path. Filtering runs on the source grid after checking auxiliary tiles. It limits luma sharpening to six levels, interpolates 4:2:0 along both axes, interpolates 4:2:2 horizontally and preserves valid 4:4:4 samples. These are local SDR display choices. They leave HDMI, EDID and HEVC signalling alone.

The [iPhone and iPad client](../prizma-ios/README.md) shares the MetalFX pipeline and adds direct touch, trackpad and pinch gestures.

## Prizma 0.22 for Mac

**Сеанс → Локальный курсор** detects an outlined desktop arrow, a narrow I-beam or a crosshair near recent absolute HID positions. On a uniform background Metal fills only matched pixels before upscaling. AppKit displays the corresponding native pointer. If the shape is unknown or the switch is off, HDMI supplies the only pointer over the video during input forwarding. No cyan ring. When the host hides its cursor, this fallback may show no pointer. AppKit keeps control of the pointer in the session panel, outside video and in view-only mode. HDMI has no cursor metadata. This is a heuristic, so themed pointers, text and very busy backgrounds can keep the remote pointer and its video latency. No HID changes.

**Изображение → Цвет источника** selects sRGB (desktop SDR, default), Rec. 709 (video SDR), or untagged output as in 0.21. Settings follow the connection profile. The existing studio-range BT.709 matrix still converts Y′CbCr to nonlinear RGB. The source tag on [CAMetalLayer](https://developer.apple.com/documentation/quartzcore/cametallayer/colorspace) lets Core Animation match the current display. The destination name comes from NSScreen, including [profile changes](https://developer.apple.com/documentation/appkit/nswindow/didchangescreenprofilenotification). No EDID or system profile modification, second gamma pass or HDR expansion. This does not measure the HDMI source's transfer function or calibrate the display.

Use `bash tests/pointer.sh`, `bash tests/color.sh`, `bash tests/ui.sh` and `python3 -IB tests/check.py`. The round trips use synthetic colors. The HEVC round trip covers one arrow fixture. The additional 1× and 2× render targets exercise all cursor templates with generated pixels.

## Prizma 0.21 for Mac

Turn on **Сеанс → Адаптивный битрейт DVBM** per profile. **⇧⌘I** includes the active target, control mode and incoming RTP counters. The setting requires noninteractive SSH to a verified RM10 and a compatible live-rate worker. No HDMI, EDID or permanent encoder setting is changed by a session.

* [RTPHealth.h](RTPHealth.h) counts received packets and new frame numbers after decryption, before FEC assembly. The one-second timer continues even when no frame completes. It does not infer network loss from gaps in RTP sequence numbers because trailing parity can be discarded by design.
* [Rate.h](Rate.h) compares incomplete frames and missing frames with RTT relative to the best observed RTT and its variation. A stopped decoder with incoming packets reacts within one sample. Complete silence takes two. Existing opt-in session recovery remains separate.
* A read-only v2 probe falls back to the v1 control protocol on RC2.9.2. V1 reduces the main VBR target down to 10 Mbit/s. The v2 [DVBM encoder](../../research/rm10-612/live-rate.h) also suspends transmission of 4:2:2 SEI, decreases the I-picture bit budget and increases quantizer floors. A severe stall can request 1 Mbit/s for the base stream. These are soft rate control targets. No emitted slice is truncated or re-encoded. The ISP sidepath stays warm and its decisions continue to drain.
* A healthy stream reopens quality in steps within its original ceiling. Failed upgrades lengthen the next wait. Returning to full color republishes the residual. The original quantizer settings are read back at startup and restored on exit from congestion. Disabling adaptation requests the original target and full color. Control retries are spaced after two failures. A stale worker nonce cannot write to another session.

Build all four workers with the same adaptive, reuse, scheduling and block flags as [build-isp-modes.sh](../../research/rm10-612/build-isp-modes.sh). Stage them as picture-WIDTHxHEIGHT. To build the matching offline RC2.9.3 LAN candidate, pass `--adaptive`, the verified RC2.9.2 LAN image, staged worker directory and a new .squashfs path to [rate-image.py](../../research/rm10-612/rc2/rate-image.py). This command performs no installation. RGB and 3440 × 1440 use different capture paths without this control.

Run `bash tests/effects.sh` for the RTP counter, wrap, fallback and rate state tests, then `bash tests/ui.sh` and `python3 -IB tests/check.py` for profile and session checks.

## Prizma 0.20 for Mac

Use **⌘P** to search available commands by name or menu. Arrow keys change the selection. Return executes it and Escape closes the palette. The streaming window releases remote keys before the search field receives focus. Commands are validated again on dispatch. **⇧⌘I** opens separate diagnostics with a ring of 300 one-second samples. Move the pointer across any graph to inspect the same instant in all nine charts. Up arrows mark peaks. Gaps count skipped frame numbers at decoder ingress. GPU completion does not count as presentation. History stays in memory and resets on a new session.

In 0.20, **Сеанс → Адаптивный битрейт DVBM** is off by default and needs the matching [rate-capable encoder](../../research/rm10-612/live-rate.h) and working noninteractive SSH with a verified host key. The normal stream continues on old firmware. Prizma stops trying after two failed control exchanges and reports unavailable. To retry, toggle the option. The negotiated base video target, limited by the board, is the ceiling for the entire viewer. Three bad samples reduce it by 10 Mbit/s down to 10. Ten healthy samples add 5 Mbit/s after a five-sample cooldown. Triggers are missing frames, RTT increase relative to the minimum, and RTT variation. Disabling the option requests the original target. A new session gets a fresh ceiling. The auxiliary layer and transport overhead do not share a strict bandwidth limit with the VBR base stream.

The authenticated SSH helper drops to kvmd and contacts a private Unix datagram socket tied to the active HDMI lease. Changes carry a fresh worker nonce, never modify the lease or persistent settings, and run after a complete picture. Replies require successful MPP configuration and target readback. RGB sessions and the 3440 × 1440 full-frame path have no live controller. To build an offline candidate, run build-isp-modes.sh with the existing MPP toolchain and stage its four picture binaries as picture-WIDTHxHEIGHT. Run [rate-image.py](../../research/rm10-612/rc2/rate-image.py) with the verified RC2.9.1 LAN image, staged workers directory and new output path. This builder has no device access.

Run bash tests/effects.sh for offscreen synthetic pixel checks, real GPU timing and rate policy. Run bash tests/metal-sizes.sh and bash tests/pointer.sh for the original compositor and pointer. The normal tests/check.py, tests/ui.sh and tests/modes.py fixtures exercise session behavior, palettes, profile persistence, graphs and synthetic decoding. The optional RateCheck --live mode sends deliberate test steps to an already established test session and must only be used in an authorized hardware window.

## Prizma 0.19 for Mac

**Ввод → Ввести текст с Mac…** (⇧⌘V) reads plain text on demand in a focused session with input enabled. Check the target field, disable Caps Lock, choose its current US or Russian PC layout and confirm. The dialog shows counts without revealing the text. The Mac clipboard is neither monitored nor changed. The client stores the speed (10, 25 or 50 characters per second), initial layout and language switch method per connection profile. It never persists the text. ⌘V retains its previous behavior.

The shortcut types physical keys. A single unsupported character or a string over 4096 UTF-16 units blocks the entire operation. Tabs, line breaks and nonbreaking spaces become regular spaces. Passing line breaks as Enter requires explicit opt-in on each use. EN/RU switching is optional and assumes exactly two layouts on the receiving end. The client sends Win+Space, Alt+Shift or Ctrl+Shift with a pause, then requests the original layout after successful completion. There is no target layout or text feedback. Check the language manually after an interruption. Esc, manual input, focus loss, view-only, disconnection and send failures stop the queue. No continuation is carried into a recovered session.

**Ввод → Сочетания** selects Astra, Citrix or off. **Настроить сочетания…** edits six rows per set per profile. Select the local ⌥⌘ key and the remote key plus Ctrl, Alt, Shift and Win modifiers. Disabled rows do not bind a key. The editor rejects duplicate sources and Ctrl+Alt+F1–F12 targets. The [Citrix Workspace for Linux keyboard guide](https://docs.citrix.com/us/en/citrix-workspace-app-for-linux/devices/keyboard.html) describes the optional Ctrl+F2 full-screen toggle. Remote command behavior depends on the client and OS configuration.

Run `python3 -IB tests/check.py` for synthetic keyboard events, timed cancellation, language switching and loopback TLS. Run `bash tests/ui.sh` for the AppKit panels, per-profile mapping, simulated pasteboard and session guards. Neither test reads the general pasteboard or sends input to an actual host.

## Prizma 0.18 for Mac

**Авто** and the menu bar icon are enabled by default. The app checks the Darwin routing table for the configured private IPv4 destinations and watches changes while idle. It reads no Wi-Fi names, sends no network probes and leaves VPN configuration to macOS.

1. **VPN** wins when the route to its configured address uses a recognized tunnel interface. An unrelated tunnel alone is insufficient.
2. **Внешний монитор** wins when the pinned external display is present or there is exactly one external display in automatic display mode.
3. **Дома** wins for a direct local route to the home address. Otherwise Prizma keeps the last choice. Routed subnets, proxies and VPNs with nonstandard interfaces can require manual selection.

Selecting a profile manually turns off automatic selection until re-enabled. Both controls persist across launches. The app suspends switching during editing, verification, connection, streaming and recovery. The menu bar extra shows the current address and profile and uses the same connection, pairing, HDMI confirmation and disconnect code as the window.

When idle with the icon enabled, closing the window leaves Prizma running. Click the Dock icon or **Показать Prizma** to reopen. Use **Prizma → Значок в строке меню** to toggle the icon, or **⌘Q** to quit. Launch an installed copy directly into the menu bar with `open -g "$HOME/Applications/Prizma 0.18.app" --args --menu-bar`. This option has no effect if the icon is disabled.

`bash tests/ui.sh` includes the profile priority rules, startup, manual overrides, an invisible NSStatusItem, menu actions, split VPN addressing, duplicate connection suppression and a route change across simulated loss and recovery.

## Prizma 0.17 for Mac

Choose **Дома**, **VPN** or **Внешний монитор** above the address, or use **Сеанс → Профиль** and **⌥⌘1**, **⌥⌘2**, **⌥⌘3**. Switching is local and available while idle. Press Return separately to connect. **Качество** still selects a display FPS limit and a requested bitrate within the current profile.

* **Дома** imports the existing Mac preferences once. The 0.16 settings remain available to older builds.
* **VPN** starts with the current HDMI signal, 60 display FPS and 30 Mbit/s. Establish the VPN in macOS first. This preset does not change networking or server access rules.
* **Внешний монитор** starts full-screen with 60 display FPS, 60 Mbit/s and **По дисплею**. With one external display, Prizma resolves it at connection time. With zero or several, choose a display manually or keep the current HDMI signal. An explicitly pinned, missing display also leaves HDMI untouched in this mode. The existing confirmation still applies to HDMI changes. The 3440 × 1440 source delivers at most 40 FPS.

The selected profile and its settings autosave locally under `PrizmaProfilesV1`. Each profile can use its own private IPv4, display choice, HDMI mode, color mode, frame pacing, display limit, rate, fullscreen, HDMI audio, retry policy, auto quality, view-only state, cursor, shortcut mapping and scroll controls. Initial profiles inherit the previous address and input preferences. Pairing and the TLS pin stay scoped to the address. Recovery limits, temporary input restrictions and permission to switch to RGB never transfer between profiles.

Run `bash tests/ui.sh` after building. It checks persistence across processes, migration, simulated displays, profile switching, AppKit controls, session guards and recovery using test-only defaults. `python3 -IB tests/check.py` checks input, HDMI and the mutual TLS fixture on loopback.

## Prizma 0.15

**Дисплей** sets the Mac display for the next connection. Choose a display during playback or press **⌃⌘M** to move the live session. A full-screen move briefly leaves its Space. The app resolves the display UUID again after the transition, then re-enters full screen only if the same session is active. A missing monitor falls back to the current window. **⌘Return** starts a connection from the home screen.

The Mac display and **Разрешение HDMI** are independent. Moving the window keeps the current stream, EDID and VDI desktop. **Авто** leaves the HDMI source alone. Choosing a different fixed HDMI mode at connection uses the existing, confirmed SSH operation. The preferred timing is shared by all clients.

**Ввод** provides system chords, scroll speed, reverse scroll and a trackpad momentum switch. **Сочетания ⌘ как Ctrl** is opt-in. While the video has input focus it maps A, X, C, V, Z, F and S to their Ctrl equivalents and ⇧⌘Z to Ctrl+Y. The ⌘V mapping uses the remote clipboard. Version 0.19 adds a separate, explicit command for typing local text. The keyboard and display buttons in **⌘I** open the same menus.

**Сеанс → Локальный курсор** uses an AppKit arrow when Metal recognizes a standard desktop arrow on a flat field near a recently sent absolute coordinate. It covers only matching pixels in the current render pass. In 0.15 through 0.21 a ring marked the target over complex content or unfamiliar cursor shapes. This changed in 0.22. Losing focus, resizing the source or muting input resets the trail. Recognition uses the current base texture and returns one integer per frame. It never sends corrective movement.

Run `bash tests/pointer.sh` for synthetic Metal checks including an HEVC round trip with FFmpeg. `python3 -IB tests/check.py` uses input doubles and a local TLS fixture. `bash tests/ui.sh` exercises display selection, a simulated two-screen handoff and recovery in an isolated preferences suite.

## Prizma 0.14

Use **Сеанс** for the following per-Mac preferences.

* **Восстанавливать соединение** retries after transport loss, sleep or five consecutive refresh intervals without valid video. The delays are 1, 2, 4, 8 and 15 seconds. Twenty consecutive intervals with video refill the budget. Recovery uses the existing pairing, checks the server certificate, refuses occupied hosts and leaves HDMI configuration untouched. RGB loss requires confirmation of the restored DVBM profile. Use ⌘D to cancel. Recovery starts in view-only mode. Press ⌘K to forward input again. A manual connection uses the saved preference.
* **Локальная метка курсора** (historical, removed in 0.22) used a system cursor ring inside the fitted video rectangle during input forwarding. It marks the local absolute target. The pointer captured from HDMI stays visible.
* **Автокачество при нагрузке** suspends local chroma reconstruction after three consecutive overloaded intervals and restores it after ten healthy ones. Persistent gaps or elevated RTT / variance also lower the next automatic recovery request by 10 Mbit/s with a floor of 10. The manual ceiling is preserved. Local layer suppression leaves the incoming stream unchanged. Network and decoder symptoms are heuristic.
* **Звук HDMI при подключении** is off by default. Enable before connecting to a compatible RC2.6 host. Stereo 48 kHz Opus feeds AudioQueue through a bounded ring. The measurement client and the iOS client do not enable this path. The host sends silence when the capture device is unavailable.

**⌘I** shows p50 and p95 per refresh for host processing from the supplied capture timestamp to packetization, packet assembly, VideoToolbox decode, the Metal queue, GPU work and the intervals from delivery of an assembled frame to GPU completion and to Metal presentation. The client intervals overlap. The network value is round-trip time. These numbers do not give optical or click-to-photon latency. A missing measurement is shown as a dash. The GPU counter takes over if presentation callbacks are missing.

For a hardware-independent recovery check run `bash tests/ui.sh`. Its synthetic transport runs the AppKit flow through loss, timeout, recovery and intentional disconnect. The isolated defaults suite also exercises sleep, cancellation, RGB switching and input restoration. The HTTPS fixture checks explicit audio opt-in, busy sessions and certificate rejection.

## Prizma 0.13

**⌘I → Режим цвета** offers separate **4:4:4 · 1080p RGB** and **4:4:4 · 1440p RGB** entries. The latter uses 2304 × 1440 and requires the experimental RM10 RGB Wide service. An installed RC2.5 supports only the 1080p RGB option. Keep Auto or Adaptive 4:2:2 for everyday use. Neither RGB option persists an EDID or enables a service at boot.

The wide mode reuses the paired host, v3 generation and 203-byte mask. The RGB grid has 36 × 45 blocks at 2304 × 1440. Auto can distinguish this from v2 Adaptive 4:2:2 at identical dimensions. Metal reconstructs matching tiles and uses base chroma on the rest. The percentage of frames with any detail is not a measure of tile coverage. Both HEVC tracks are lossy. See [live measurements and limitations](../../research/rm10-612/rc2/RGB-RESULTS.md).

## Prizma 0.12

Prizma is an independent macOS client. The host application remains RM10 HDMI. The old directory name in this checkout is kept for the benchmark scripts. On first use, Prizma imports only the connection and video preferences of local.rackside.Native. New settings stay under local.mindw0rk.Prizma. If the new per-host profile is absent, the app reads the original local certificate and key in place. Keep that Application Support directory. A network filter may need a new rule for the new executable.

Choose **Режим цвета → Adaptive 4:4:4 · RGB** before connecting or in the **⌘I** panel while using 2304 × 1440. Confirm the temporary HDMI switch. Prizma asks the paired server about availability and uses strict noninteractive SSH with a trusted host key to start the [one-session RGB service](../../research/rm10-612/rc2/RGB.md). RC2.5 requires a disconnected loop-out, the qualified SDR source and a saved 2304 × 1440 DVBM profile with Adaptive 4:2:2. The temporary session requests 1920 × 1080 at 60 Hz. A display change may disrupt a remote desktop.

Select Adaptive 4:2:2 in the panel to disconnect RGB, wait for the original DVBM profile and reconnect. Closing RGB also restores the regular profile. Auto, base 4:2:0 and ⌘9 control local processing. A percentage describes frames using any color detail. The second encoder covers only stable blocks. Neither the label nor a high percentage proves exact color reproduction. The client never writes the temporary 1080p EDID to the normal profile.

## Native 0.11 (historical)

The AppKit home panel saves settings in local.rackside.Native. **Проверить** uses the existing client identity to check the server pin, RM10 HDMI application and current viewer status without starting a stream. The presets change only the HEVC target and local frame cadence. Maximum requests 60 Mbit/s at 60 FPS, Balanced requests 30 at 60 and Economy requests 10 at 30. Manual rates are 10–60 in steps of 10. A server cap or VBR may lower the actual payload rate.

**HDMI** defaults to Auto. That leaves the source untouched and uses the dimensions decoded from the SPS for Metal and pointer coordinates. The initial Moonlight request in Auto stays at 2304 × 1440. The four explicit modes are 2304 × 1440, 1920 × 1200, 2560 × 1440 and 1920 × 1080. On Connect, explicit selection requires preconfigured root key authentication and a trusted host entry for /usr/bin/ssh. The app checks paired HTTPS first, runs SSH in batch mode and refuses unknown hosts. A change requires confirmation and persists globally on the RM10. It can interrupt the host display and VDI. The profile and session are rechecked before applying the change through the board controller. Only an explicit refusal due to busy capture before any write is retried, within a 16 s retry window. A viewer, a different profile or an ambiguous error stops the operation. After a hotplug, verify the new signal before launch. Returning to a previous mode also requires confirmation.

**Сеанс → Панель сеанса (⌘I)** shows the current frame rate, received HEVC payload rate, control-channel RTT and mean time from a complete HEVC access unit on the Mac to Metal presentation. Missing presentation timestamps yield a GPU rate and no presentation time. These measurements omit HDMI capture and encoding. The GPU-only fullscreen layout is restored when hiding the panel in the surface experiment. **⌘1–4** select 60, 30, 20 and 15 FPS on the Mac. The server requires 60 FPS. Every picture is decoded and advances chroma history. The gate selects which picture numbers can reach the renderer. The bitrate selector in this panel changes the next connection. **⌘K** toggles mouse and keyboard forwarding and saves the local choice. The automatic fullscreen option returns the window on disconnect.

**Цвет на Mac** selects automatic, base 4:2:0, Adaptive 4:2:2 or experimental Adaptive 4:4:4. **⌘9** toggles the local adaptive layer. Automatic accepts the matching format when available. 4:2:2 uses the 2304 × 1440 DVBM path. The 1920 × 1080 4:4:4 option requires the [separate RGB888 sender](../../research/rm10-612/dual444/README.md). Selecting a mode never starts that sender. Normal 1080p and the two other HDMI sizes display 4:2:0. The HUD reports actual frame coverage. An absent or malformed suffix and an unavailable generation use base color.

[Chroma444.m](Chroma444.m) reuses the v3 wire parser and hardware-only auxiliary decoder. It holds at most one pending decode and one cached generation. Each picture carries its own 128-byte mask, covering 30 × 34 tiles. [Video.metal](Video.metal) reconstructs vertical and horizontal chroma directly from the two NV12 surfaces, saturating after each axis. No intermediate full-frame RG8 image is allocated. The residuals have already undergone lossy HEVC coding. Exact agreement with join4 checks the reconstruction math alone.

## Native 0.10

Select **Prizma → Показ кадров → Прогноз Metal · 0.10** before connecting to opt into the experimental presenter. **Сразу · 0.4** remains the default. Both use two drawables, the same 4:2:2 renderer and an identical display-rate hint. The hint callback never schedules a predicted frame. No framebuffer timestamp polling is involved.

[PresentPredictor.h](PresentPredictor.h) estimates the next display from confirmed Metal presentation times. It requires two consecutive intervals within 1.1 ms and an acknowledgment for the preceding submission. The last interval has 25% weight after warm-up. Only a narrow band of spare time qualifies for a delayed call. Once submitted, the GPU can start immediately. The serial renderer waits for scheduling before calling the drawable's present method, preserving submission order. It asks the OS to wait at most 650 µs in the normal case. After repeated long waits near 60 fps it can try the midpoint between presentations with up to 2.2 ms of requested delay. The midpoint is an experiment, not evidence of a panel refresh. The thread may resume late. A missed target triggers eight feedback events of backoff. Stale or missing feedback bypasses the timer.

[Offline comparison and trace format](offline/README.md). For a history-only check with prior 0.4 recordings use

```sh
clang -std=c11 -O2 tests/replay-predict.c -o /tmp/replay-predict
python3 -IB tests/replay-predict.py /tmp/replay-predict /path/to/*-fixed.rows
```

Replay approximates the decision time with Q and delivers P at p. It cannot estimate the change in latency caused by a different present call.

## Native 0.8

Select **Prizma → Показ кадров → Резервный буфер · 0.8** before
connecting to try temporary drawable capacity. Immediate 0.4 is the default.
Both modes render immediately, use a single pending decoded frame and
keep the standard 0.4 window layout. The GPU work and chroma path are identical.

[DrawableBudget.h](DrawableBudget.h) checks the measured duration of
`nextDrawable` on the serial render queue. It requests a short increase
of `maximumDrawableCount` only after two consecutive stalls at normal input
cadence. AppKit applies changes asynchronously. The render queue reads back
the acknowledged limit before any further request. A bounded window,
presentation feedback and a cooldown limit backpressure. No redraws are generated.
The [offline benchmark](offline/README.md) includes both recorded arrival
patterns and separate burst and buffer pressure controls. Synthetic buffer
retention is compiled exclusively into the benchmark.

## Native 0.7

Select **Prizma → Показ кадров → Полный экран Metal · 0.7**
before connecting and press ⌃⌘F during a session. In a native full-screen
Space the opaque Metal view becomes the entire window content. Returning
to windowed mode or ending the session restores the original container,
toolbar and input mapping. The aspect-fit image and pointer share the same
bounds. Both modes reuse the 0.4 immediate renderer and the source resolution.

The [full-screen benchmark](offline/README.md) compares both layouts within
one AppKit Space. Apple describes [direct-to-display eligibility](https://developer.apple.com/documentation/metal/managing-your-game-window-for-metal-in-macos).
Check the actual path with Metal HUD separately from latency tests.

## Native 0.6

Choose **Prizma → Показ кадров** before connecting. **Display Link · 0.6**
uses a dedicated CAMetalDisplayLink run loop. **Display Link + VSync · 0.6**
also enables layer display synchronization. **Сразу · 0.4** remains the
default. The session choice is independent of the ⌘9 chroma switch.

Each update supplies one drawable, a submission deadline and an estimated
presentation time. A decoder wake-up can still provide a picture during an
open update. No polling loop, duplicate pictures or extra decode queue are
needed. The worker commits the GPU work and calls present on the provided
drawable. Each callback owns at most one frame. The offline benchmark logs
the predicted time separately from the actual presentedTime. See the
[benchmark instructions](offline/README.md) and Apple's documentation for
[submission timing](https://developer.apple.com/documentation/quartzcore/cametaldisplaylink/update/targettimestamp)
and [frame latency](https://developer.apple.com/documentation/quartzcore/cametaldisplaylink/preferredframelatency).

## Native 0.5

The earlier choices are adaptive presentation (0.5), immediate submission (0.4) and the baseline renderer (0.3). The interactive default is **Сразу · 0.4**. The fixed path had a lower median and p95 in the full-size replay. The
adaptive path is experimental, especially in full-screen sessions. The choice lasts until the app exits. Headless measurements use
adaptive pacing by default. The standalone player sets the policy explicitly.
The separate ⌘9 control still applies only to Adaptive 4:2:2.

For 59.94 fps video, the adaptive policy tracks arrival jitter and Metal
presentation feedback. During bursts it can submit the presentation from
the GPU completion handler. A one-frame recovery window avoids rapid
changes. If a deferred picture is still outstanding at the next decision,
or three successive decisions request GPU completion, the policy falls
back to 0.4 until 12 consecutive observations are clear. This bounds
feedback loops without waiting to receive or decode new pictures.
A gap in frame IDs or a long pause resets the history. The render
queue never sleeps to match an estimated arrival. The two drawable slots
and existing latest-picture limit stay in effect. See
[offline replay and timing definitions](offline/README.md).

## Native 0.4

The new Metal path reuses the current frame's texture wrappers on the next
eligible comparison. It keeps at most one previous frame and one auxiliary
surface. Mask buffers return to a small pool when both the GPU and Metal
presentation handlers have released them. The 120 Hz request stays in
place. Select **Сразу · 0.4** to compare this path with adaptive pacing.

See the [offline benchmark](offline/README.md) for the independent player,
measurement definitions and local replay commands.

## Native 0.3

The client presents the latest decoded picture immediately. During viewing it requests latency-critical scheduling and, on a high refresh panel, a display link up to 120 Hz. Video output still follows the source at about 60 frames/s. The display link does not duplicate video. The build uses an isolated copy of the pinned Moonlight sources to omit the two mouse events otherwise sent at startup. It keeps normal user input.

## Build

Use macOS on arm64 with Xcode command line tools, CMake, Git and Homebrew OpenSSL 3 and Opus. The default target is the host OS major version. The local ad hoc build is intended for testing on that Mac. No signing identities, keys or client profiles are bundled.

```sh
cd src/rackside-native
export OUT="$HOME/Library/Caches/local.mindw0rk.Prizma/build"
./build.sh
export ML_CLIENT="$OUT/moonlight-common-c"
export EXE="$OUT/Prizma.app/Contents/MacOS/Prizma"
open "$OUT/Prizma.app"
```

An existing pinned checkout can be selected by exporting ML_CLIENT **before** building. The app uses local settings under local.mindw0rk.Prizma.unified and imports the 0.26 profile list once. Enter the RM10 private IPv4 address and click **Подключиться**. For a new profile, click **Продолжить** and enter the PIN on the RM10. A fresh identity lives in the per-host directory under ~/Library/Application Support/Prizma. Existing paired measurement directories can be referenced read-only by an explicit host-to-directory mapping in the PairedProfiles defaults dictionary. Only uid, mac.crt, mac.key and server.pem are read. Never put a profile in this repo. The --check mode below only reads authenticated server information and the app list.

- **⌘9** toggles the local adaptive layer. The host can continue sending residuals. The percentage in the window counts rendered frames with color detail, not the fraction of image area.
- **⌃⌘F** enters and leaves fullscreen. **⌘D** disconnects. **⌘Q** quits.
- Mouse coordinates are absolute. Physical keys use the host layout. Command stays local except for explicitly enabled editing shortcuts. Unchecking **Ввод** mutes both keyboard and mouse. Focus loss releases held keys and buttons.
- **GPU** designates the processing rate when Metal presentation callbacks are unavailable. No display latency is inferred.

## Checks

The local fixtures require Python 3, OpenSSL and FFmpeg with hevc_videotoolbox. Run from this directory with the above variables. The loopback fixture uses temporary certificates, an isolated server and input doubles. The grid fixture checks actual GPU completion and tile counts. The shared smoke test writes numeric pattern.rows in the selected temporary directory.

```sh
python3 -IB tests/test_device_bridge.py
bash tests/device.sh
bash tests/text_capture.sh
adapters=../../research/rm10-612/dual422
clang -std=c11 -Wall -Wextra -Werror -O2 -fsanitize=address,undefined tests/drawable.c -o "$OUT/drawable"
"$OUT/drawable"
clang -std=c11 -Wall -Wextra -Werror -O2 -fsanitize=address,undefined tests/pacing.c -o "$OUT/pacing"
"$OUT/pacing"
python3 -IB offline/test_benchmark.py
clang -O1 -g -fsanitize=address,undefined tests/annex.c -o "$OUT/annex"
"$OUT/annex"
clang -O3 -fobjc-arc -I"$adapters" tests/MetalCheck.m -framework Metal -framework Foundation -o "$OUT/metalcheck"
"$OUT/metalcheck"
clang -std=c11 -Wall -Werror -O2 -fsanitize=address,undefined tests/session-policy.c -o "$OUT/policy"
"$OUT/policy"
opus=$(brew --prefix opus)
clang -g -O1 -fsanitize=address,undefined -I"$ML_CLIENT/src" -I"$opus/include" tests/audio.c "$opus/lib/libopus.a" -framework AudioToolbox -o "$OUT/audio-test"
"$OUT/audio-test"
python3 -IB tests/check.py
python3 -IB tests/grid.py "$EXE"
python3 -IB tests/modes.py "$EXE"
bash tests/ui.sh
clang -O3 -fobjc-arc tests/Metal444.m -framework Metal -framework Foundation -o "$OUT/metal444"
"$OUT/metal444"
smoke444="$PWD/../../research/rm10-612/dual444/smoke.py"
(cd "$OUT" && RM10_INDICATOR=1 python3 -IB "$smoke444")
smoke="$PWD/../../research/rm10-612/dual422/enhanced/smoke_app.py"
(cd "$OUT" && python3 -IB "$smoke")
"$EXE" --check
```

For a synthetic replay on the active display, run `python3 -IB tests/compare.py "$EXE" "$OUT/replay"` with an unused output directory. Optionally add `--old /path/to/0.1/executable`. This writes numeric rows and shows a small solid indicator. Hardware display sleep prevents presentation timing. The indicator uses a separate output pass. It measures compositor scheduling on this Mac, with no display of input pixels.

For the matched 0.1 vs 0.2 test, set OLD to the previous executable and use a new directory. Both windows stay masked and only GPU completion times are compared.

```sh
python3 -IB tests/compare.py "$EXE" "$OUT/paired" --old "$OLD" --masked
```

To repeat the local presentation experiments, set RM10_PACE for the measurement child. The modes are base (0.2 timing), activity (latency-critical activity only), hint (CADisplayLink only), both (0.3 viewing default), metal (CAMetalDisplayLink delegate), commit (direct present after commit) and triple (three drawables). The interactive client ignores the variable. H rows measure callback cadence. P measures actual presentations of the solid test panel. They have different rates. The panel requires an awake, visible Mac desktop. For a matched replay, pass --old with the previous binary and keep the panel enabled.

Only measurement mode reads RM10_INDICATOR=1 (solid panel), RM10_SYNC=1 (display sync), RM10_CPU=1 (CPU reference), or RM10_COMPUTE=1 (compute comparator). V encodes GPU eligibility, indicator, sync and vertex mode in bits 0 through 3. M encodes suffix NAL present, generation parsed, in-place assembly and enabled state in bits 0 through 3. D records decoder readiness. B and G provide the final tile count and GPU completion. The real application uses the vertex path when available and disables forced display sync.

For a live comparison reserve the HDMI session first. From a private analysis directory containing build/private and build/probe.dylib built with RM10_METAL_PIPE=1, run each command with a fresh label. The probe and private pairing are described in [the measurement protocol](../../research/rm10-612/dual422/enhanced/README.md).

```sh
python3 -IB "$SRC/bench.py" live "$RM10_HOST" nativea23 "$EXE" --pipe
python3 -IB "$SRC/bench.py" live "$RM10_HOST" enhanceda23 "$ENHANCED" --pipe
python3 -IB "$SRC/bench.py" live "$RM10_HOST" enhancedb23 "$ENHANCED" --pipe
python3 -IB "$SRC/bench.py" live "$RM10_HOST" nativeb23 "$EXE" --pipe
python3 -IB "$SRC/bench.py" report nativea23 enhanceda23 enhancedb23 nativeb23
```

SRC is the absolute path to src/rackside-native. ENHANCED is the instrumented Moonlight RM10 executable. The pipe mode uses a common external receiver. Omit --pipe for both clients to compare their own network stacks after granting local network access. Never combine the two methods. By default a live run lasts 15 seconds and the analyzer measures a 10-second window beginning two seconds after the first decode unit. Use live --seconds 25 and report --seconds 20 for a longer capture. The analyzer rejects an incomplete window. CPU is percent of one core, measured from the child process Mach counters. Memory is median physical footprint and RSS. Both exclude the separate receiver. Host SOF correlation also needs synchronized device traces and metal_report.py.

See [direct UDP](DIRECT.md) and [the initial external receiver comparison](RESULTS.md) for the measured scope and remaining limitations.

### Recheck recorded decisions

For an offline series, set `SERIES` to a directory containing its numeric
rows. Check the scheduler independently with the original arrival, submit and
previous-presentation feedback observations. This checks the decisions only.
Testing physical presentation requires the player and a visible screen.

```sh
clang -std=c11 -Wall -Wextra -Werror -O2 tests/replay-pacing.c -o "$OUT/replay-pacing"
python3 -IB tests/replay-pacing.py "$OUT/replay-pacing" "$SERIES"/*-adaptive.rows
```
