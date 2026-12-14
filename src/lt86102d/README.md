# lt86102d

Controller for the Lontium LT86102SXE HDMI splitter of the Comet Pro (GL-RM10). It replaces the
vendor's closed `lt86102sxe_setup`, which offered the computer 1080p at every start because of a state
bug.

The splitter copies the computer's HDMI signal to the capture chip (LT6911C) and to the HDMI loop-out.
`lt86102d`:

- initialises the chip and gives the computer the capture chip's EDID: 4K30 when there is no monitor on
  the loop-out or the monitor accepts 4K30, 1080p otherwise;
- passes the loop-out monitor's HDR to the computer: its HDR static metadata and colorimetry blocks (not
  its deep colour, which lets the computer send more than the declared TMDS clock; a Mac sends HDR as
  YCbCr 4:2:2, other computers may send 8 bits); the computer decides whether to send HDR. The monitor's
  EDID is not trusted: HDR is passed only when its HDR block has the 3 bytes CTA-861 needs at least and its
  colorimetry block, when there is one, has 3 (longer blocks are cut to the 6 and 3 bytes that standard
  defines); otherwise the computer sees a monitor without HDR. Only SDR and PQ (SMPTE ST 2084) are passed,
  not HLG (the capture chip's driver takes BT.2020 as PQ and cannot tell HLG), so a monitor with no PQ is one
  without HDR;
- rewrites the EDID only when it changes, so the computer's screen does not blink for nothing;
- writes the EDID again when the input has a picture and the capture chip has had none for 9 s (up to
  3 times, 30 s apart): a computer that switches HDR on or off can leave the capture chip without it;
- tunes the receiver equaliser when the input clock changes and switches the outputs on and off;
- gives the computer the loop-out monitor's identity (maker, product, serial, name) and colours (gamma
  and chromaticity), so it sees that monitor and uses its colour profile; the name is copied only when it
  is printable ASCII text with something other than spaces in it, ended by a line feed or NUL and padded
  with line feeds, NULs or spaces (it reaches the computer with a line feed and spaces), otherwise the
  computer keeps the capture chip's name;
- keeps the vendor program's interface: `SIGUSR1` and `SIGUSR2` close and open the loop-out in privacy
  mode 3 (`/etc/kvmd/user/privacy`), and `hdmi_out` in sysfs reports the loop-out.

Single C file, no dependencies. The register sequences come from I2C traces of the vendor program.

## Build and test

The image build compiles it (`transition/compile.sh`, arm64 container) and runs the EDID test first. By hand,
on an arm64 Linux:

```sh
gcc -O2 -Wall -Wextra -Werror -o lt86102d lt86102d.c
gcc -O2 -fsanitize=address,undefined -o edid_test test/edid_test.c
./edid_test test/edid-capture.hex test/edid-monitor-4k.hex test/edid-4k-expected.hex
```

Options: `-p <file>` reads the privacy mode from another file; `-w <socket>` makes privacy mode 3 close the
loop-out while a process holds that Unix socket (seen in `/proc/net/unix`), instead of following the
signals. The system points it at the `ustreamer` socket: kvmd runs the streamer only while someone
is watching. `-v` logs debug messages; `-l <ms>` sets how long the hot-plug line stays low after a new EDID
(default 4000: shorter pulses make macOS re-read the EDID but keep its old mode).

## Optional QHD timing

The experimental `-q` option adds a 2560×1440 detailed timing to the CTA extension only with no monitor on loop-out and room for the descriptor. It leaves the preferred timing unchanged. The calculation uses [CVT reduced blanking](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/drm_modes.c#L725-L772) at 241.50 MHz, 2720×1481 total, about 59.95 Hz. The normal service omits the flag. The fixture test checks checksums, preferred timing, duplicate prevention and the existing 1080p and monitor policies. The optional -Q flag makes QHD preferred on a headless input, moving the original preferred timing to the free CTA slot and keeping the 1080p fallback. With a loop-out monitor both flags leave the normal monitor policy intact. The [Moonlight RAM deployment](../moonlight/README.md#optional-qhd-input) verified native 2560×1440 NV12 capture at 59.95 Hz on RM10. Starting the daemon on hardware can trigger a hot-plug event.

The headless `-M` and `-W` flags select 16:10 preferred modes with reduced blanking. RM10 measured 2304×1440 at 59.94 Hz (218.75 MHz) and 1920×1200 at 59.95 Hz (154 MHz). The same 1080p fallback and loop-out rules apply. The EDID controls signal timing only. A host or remote desktop may keep a smaller viewport.

## Not covered yet

- The vendor program could copy monitor-name descriptors from `/etc/kvmd/user/edid.txt` when both
  outputs are connected. `lt86102d` uses the capture chip's EDID as is.
- Tested with a 4K monitor on the loop-out. Monitor hot-plug and a 1080p-only monitor are still to test.

## TX1 diagnostics and optional EDID recovery

With `-v`, check TX1 and TX3 hotplug status, splitter reset and each failed
DDC block/segment. The I²C log identifies a failed transfer to the splitter
at 0x38. A DDC failure is a separate transaction through the splitter to the
sink. An absent TX1 skips that transaction. The daemon also distinguishes
a missing extension, a bad header, an invalid CTA format and a checksum error.

The optional `-M -F` profile uses the existing capture fixture only after
three failed two-block reads with TX1 present, TX3 absent, no successful
EDID cached and no splitter I²C error during those reads. It checks the
hotplug state again before using the fixture and verifies both checksums
and the 2304×1440 preferred mode. A changed port mask drops the fallback.
The normal service does not request this mode. Neither profile flashes the
LT6911C. Publishing an EDID can interrupt HDMI input.

The mock tests run without a board. From this directory on Linux run

```sh
gcc -O1 -g -fsanitize=address,undefined -o /tmp/rm10-ddc-test test/ddc_test.c
/tmp/rm10-ddc-test
```

The EDID fixture test above verifies the embedded capture bytes as well.
