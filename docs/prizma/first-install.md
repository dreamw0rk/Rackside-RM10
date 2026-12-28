# Start with a GL-RM10

[Русский](first-install.ru.md) · [Apple clients](https://github.com/dreamw0rk/Rackside-RM10/releases/tag/prizma-0.41) · [Pair an existing host](README.md#pair-and-connect)

> [!IMPORTANT]
> **There is no public Prizma OS installer for a factory GL-RM10 yet.** The `prizma-0.41` download contains Mac and mobile clients. The board needs its own streaming service before either client can connect.

## Which setup do you have?

| Your RM10 | What to do now |
| :--- | :--- |
| New or running GL.iNet firmware | Keep the installed system. Use the [Comet Pro guide](https://docs.gl-inet.com/kvm/en/user_guide/gl-rm10/) for the manufacturer's KVM. You can install the Apple clients, but pairing with Prizma needs a compatible host. |
| Running Rackside OS | Keep your working installation. The [Rackside installer](../../RACKSIDE.md) installs Rackside OS. It does not install Prizma OS or the current Prizma Stream service. |
| Already offers **RM10 HDMI** with PIN pairing | Follow the [client setup](README.md). Start with a 60 fps view-only session. No firmware write is required to install the clients. |
| Unsure which software is installed | Check the board's system information and ask whoever set it up whether **RM10 HDMI** and pairing are enabled. A working web KVM by itself does not establish compatibility. |

## If you already have a compatible host

1. Connect the target's HDMI output to the RM10 input. Use the USB link for keyboard and mouse control. Put the board and client on a trusted network. Start with wired Ethernet on the board.
2. Install [Prizma Daily for Mac](README.md#mac) or [build Prizma Mobile in Xcode](README.md#iphone-and-ipad). The phone needs its own pairing.
3. Press **+**, enter the board's local IPv4 address and select **Подключиться**. Enable **Только просмотр** first on Mac. On mobile the session starts in view mode.
4. When prompted, select **Продолжить** and enter the four-digit PIN on the RM10 within 45 seconds. Check that you see the expected computer before enabling input.
5. If the board does not offer pairing, stop here. Check the host service and network. MCP registration is unrelated to pairing.

## What the files are for

- The two ZIPs in [Releases](https://github.com/dreamw0rk/Rackside-RM10/releases) are Apple client packages. GitHub's automatic **Source code** archives contain this fork. None of them can be uploaded to a firmware updater.
- [src/moonlight](../../src/moonlight/README.md) and the [RC2 slot notes](../../research/rm10-612/SLOT.md) document earlier experiments. The current Prizma OS and Prizma Stream build trees are separate. The RC2 scripts are not a route from a new board to the current system.
- The lab's **2Q.18 revision 3** package is a signed root filesystem update. It needs an existing compatible boot manager, kernel, device tree and trusted update key. It lacks the initial boot environment and owner setup. The update is not part of this release.

Do not submit a client ZIP, a slot update, a standalone boot image or a partition backup to the GL.iNet web updater or U-Boot. If you need to return to the manufacturer's system, follow [GL.iNet's recovery instructions](https://docs.gl-inet.com/kvm/en/faq/how_to_unbrick_kvm_via_u-boot/) with the correct vendor firmware for the exact model.

## Offline results

28 December 2026 · Prizma OS 2Q.18 hw18 · [Test record](first-install-checks.json)

| Check | Result |
| :--- | :--- |
| Embedded system E | Two builds using the same lab key matched byte for byte. The base HEVC boot image left 864,536 bytes in the 32 MiB partition. The full update retains the optional 4:2:2 codec. |
| File recovery | The original files matched after four interruption points in each of three models. The archived Rackside RC2 setup and the single GL.iNet 1.11.0 beta3 boot backup used synthetic user data. |
| GL.iNet 1.10.3 model | The third model checked the pinned package SHA-256 and partition description. A temporary copy of the ext4 template was expanded from 8 MiB to 1 GiB. The contents of all three original files were preserved. |
| ARM64 boot | All nine QEMU checks passed with both synthetic storage and the copied vendor template. Input started disabled. An incomplete update was rejected. The unconfirmed revision 3 trials timed out in 180.56 s and 180.58 s. Each returned to E on the next boot. |

A vendor package is not a snapshot of the storage in a particular unit. The filesystem expansion was modeled only on a temporary file. Do not repeat it on a board. QEMU loaded the kernel directly, without the vendor bootloader. Physical recovery after loss of power during the first write is still unverified. The disposable test-signed kit is not distributed.

## What we need to verify before a first-install release

- Identify supported board variants and starting firmware. Refuse unknown layouts before writing anything.
- Verify an independently trusted initial package, preserve that unit's recovery material, and initialize a new owner with remote input disabled.
- Rehearse preparation, interruption and byte-for-byte rollback on **offline copies**. A restored file alone does not establish recovery on the board.
- On a spare unit, verify recovery of the shared boot area even when Linux cannot start. Check cold boots, interrupted installation, video, input and a return to the original system. A/B rollback only helps once the slot manager can start.
- Publish the supported combinations, installer, recovery procedure, source and license inventory, checksums and signature verification together.

Until those steps are complete, use this page to distinguish the existing clients from a future first-install kit.
