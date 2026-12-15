# rm10-extras

Pages the PiKVM web does not have, as kvmd extras: each one shows in the PiKVM menu and sits behind the
same login. One Python service (`rm10extras`, aiohttp, like kvmd) serves all of their APIs. Plan and
order in [docs/dev/phase4.md](../../docs/dev/phase4.md).

| Folder | Installed at |
| :--- | :--- |
| `rm10extras/` | `/usr/lib/rm10-extras` |
| `extras/<page>/` | `/usr/share/kvmd/extras/<page>`: the menu entry (`manifest.yaml`) and the nginx locations |
| `web/<page>/` | `/usr/share/kvmd/web/<page>`: the page, on PiKVM's own stylesheets |
| `helpers/` | `/usr/libexec/rm10-extras`: root helpers, one sudo rule each (`net-apply`, `port-apply`, `auth-apply`, `sys-apply`, `approval`; `approval_core.py` is a module they load, not a command) |
| `test/` | run on the build machine by the Buildroot package |

The service runs as `rm10-extras`. systemd makes its socket (`rm10-extras.socket`,
`/run/rm10-extras/extras.sock`) readable only by nginx's user, and nginx checks the web login before
proxying `/api/extras/...` to it. Changes must be JSON (a form on another site cannot send one) and come
from the same origin. The front screen gets a second socket, `/run/rm10-extras/screen.sock`, with only
the network routes, the SSH, serial console and virtual media switches (`/api/extras/privacy/ssh`, `/serial` and `/media`) and the
setup code (`/api/extras/setup/code`); the screen changes them only behind its PIN, and cannot add keys. Anything that needs root goes through a small helper called with `sudo`, one rule
each.

## Languages

The web pages are English only, like PiKVM's own; only the front screen (`src/rm10-screen`) speaks
Portuguese. Messages written by the service itself (errors of a join, a check, a download) are English too.

## Network

- **Wi-Fi**: talks to `wpa_supplicant` through its control socket (the `netdev` group). Scan, join, forget
  and order the saved networks. Joining runs as a job the page follows: if the new network does not connect
  in 30 seconds, or the password is wrong, the device removes it and goes back to its saved networks. WPA2
  passwords are saved as the derived key (PBKDF2), not as typed; WPA3-only networks need the password itself.
  Enterprise, WEP and OWE networks are not offered. A saved network is joined again by its id
  (`wifi/join`), with the key it was saved with; asking for the network already in use answers done.
- **Cable and device name**: through the root helper `helpers/net-apply` (sudo). Settings go to
  `/userdata/system/network` and `network-state` loads them at boot, over the image's defaults in
  `/usr/lib/systemd/network`. A cable change undoes itself after 2 minutes unless the page, still able to
  reach the device, confirms it. Left out of the canvas for now: turning Wi-Fi off and the MTU.
- **Time zone**: `net-apply timezone` takes a zone of the system's `zone.tab` (or UTC), saves it in
  `/userdata/system/network/timezone` and links `/etc/localtime`; `network-state` links it again at boot.
  The page offers the browser's zone in one tap; the front screen picks it in Display > Time zone.

## System

`system.py` and the root helper `sys-apply`. Shows the two system images (`os-slot`: which one runs,
each one's build, read once from an image that is not running and cached beside it), and goes back to the
other one (`os-slot try`, then a restart: it stays only if it starts). Time servers go through
`net-apply ntp` to `/userdata/system/network/ntp`; `network-state` writes them for `systemd-timesyncd` at
boot. The logs are a .tar.gz packed by the helper (this boot's journal, the kernel log, the logs saved in
`/userdata/system/logs`, the system's state). Restart and factory reset run the same scripts as the reset
button.

Updates are installed by root, which checks them itself: `sys-apply` copies the staged image (never a link) into
its own folder while hashing it, takes `manifest.json` and `manifest.json.sig` the service staged beside it,
verifies the ML-DSA-65 signature, the sha256 and size, the version (newer than the running one) and the
`ACCESS_POLICY`, and installs without a code only a signed image that passes. Anything else needs the front
screen's code (`sys-apply install-request`, then `install-update --id <id> --code -`). A copy waiting for a code
is swept when its request ends, at every `sys-apply` call and at each service start. `update.py` drives it
(job `copying`, then `approving` with the request's id; the page's dialog sends the id and the code, the code on
stdin; Discard runs `sys-apply install-cancel`), and the front screen's own unsigned install reads the code itself
(it alone can) and posts it to `update/screen/approve`. The status the pages poll is `rm10extras/approval.py`
(shared with the SSH keys). See
[docs/dev/system.md](../../docs/dev/system.md).

### Moonlight on local HEVC images

When the installed HEVC controller is present, the authenticated System
page also serves GET and POST `/api/extras/system/moonlight`. GET reports
state without disclosing endpoints or pairing secrets. For service control
POST takes an action of enable, disable, normal, dvbm or retry. For a video
change send action **video** with a **video** object containing exactly the
eight settings returned by GET. The controller validates the complete profile
and checks for an idle session. RC2.3 persists the accepted profile on the
board and reports **videoFallback** when it cannot read the saved settings.
See [slot startup and rollback](../../research/rm10-612/SLOT.md).
The helper never accepts arbitrary command lines, addresses or PINs.

## Setup by phone

`phone.py`. The front screen starts the device's own Wi-Fi (`net-apply ap start`, which writes a new
password and starts `rm10-ap.service`) and shows it as a QR code. On that Wi-Fi nginx serves only the page
(`web/phone`) and `/api/extras/phone/` on 10.42.0.1:80, without the web login, and only to clients in 10.42.0.0/24 (`allow`/`deny` in the nginx
server block; Linux accepts 10.42.0.1 on eth0 too); the logged-in server does not route those paths. The page scans, joins (the network page's own join job) and follows the job. Every page
route answers 409 while the own Wi-Fi is off. `net-apply ap start` refuses (exit 2, "ap-clash:", the screen shows its own text for the 409) while any interface but ap0 and lo has an address in 10.42.0.0/24 or `ip -4 route show table all` has a route there that does not go out of ap0, and the watcher closes it if one appears. `totp-off` and `totp-set` clear the count of wrong codes where root (direct) or a new key makes it moot; the count is written before a code is compared, and a failed write exits 1 with nothing compared. It closes after 10 minutes, on the screen's X, or 30 s after
a join from the page succeeds. The on flag is cleared only after `net-apply ap stop` succeeds (a failed stop
keeps it on and the watcher retries), the service runs the same stop at startup, and `rm10-ap.service` has
`StopPropagatedFrom=rm10-extras.service` and `RuntimeMaxSec=660`, so the own Wi-Fi never outlives its timer.

## HDMI colorimetry (HDR)

`colorimetry.py`. `GET /api/extras/hdmi/colorimetry` (web socket, behind the login) answers
`{"word": "bt2020"|"bt709"|"bt601"|"srgb"|"unknown", "hdr": true|false|null}` from
`/sys/bus/i2c/devices/1-002b/colorimetry`, the capture driver's word (BT.2020 is HDR; `hdr` is null for
`unknown`). The service runs unprivileged and the file is world-readable, so nothing needs root. With
`?after=<word>` it is a long poll: it answers at once if the word is not `after`, else when the word changes
or after 25 s. One thread, shared by all the waiting requests, does `poll(POLLPRI | POLLERR)` on the file
(sysfs notify) and wakes them; at most 16 requests wait, the next ones get 429. A waiting request looks at its connection every second and leaves when the client has gone (aiohttp does not cancel a handler by itself). `after` must be one of the
five words (400 otherwise) and no part of the request reaches the filesystem. Without the file (an older
kernel) the word is `unknown`, `hdr` null, and nothing waits. The KVM page's HDR switch (`web/share/js/hdr.js`)
follows it in Auto while the page is visible.

## Front screen PIN

The privacy page shows whether the front screen has a PIN and can remove it, for a lost PIN: the web login is
the proof. The screen's settings file holds the PIN's hash and stays the screen's only, so `port-apply
screen-pin status|off` reads and changes it as root. Setting a PIN happens on the screen itself.

## First password

The image has no web password. While there is none, `kvmd-state` makes `/run/rm10/web-setup` and nginx
sends the login page to `/setup/`, which works without a login, as does `/api/extras/setup/`. The page asks
the service for a code (6 digits, 10 minutes, 5 tries, a new one at most once a minute) that only the front
screen's socket serves; the code and the password typed twice create the `admin` user through
`helpers/auth-apply` (sudo), which reads the password on stdin and refuses once the web has one. Then the
flag goes and the page sends to the login. Both unauthenticated route sets (`/api/extras/setup/` and `/api/extras/phone/`) answer 403 unless X-Extras-Host, which nginx sets from the browser's Host, is an IP address, the device's name or its name.local (`errors.own_host`); the setup `state` route still asks `auth-apply has` first, so a stale flag clears. A "no password" answer is cached for 2 s, a "has a password" one for good.

Tested on the device (2026-12-07): state, scan, a hidden network that does not exist and a wrong password
(both went back to the saved network with the saved file unchanged). Not yet tested: joining a second real
network.

## Privacy and ports

- **HDMI output**: the loop-out mode (always on, off while someone watches, always off) in
  `/userdata/system/kvmd/privacy`, through `helpers/port-apply`; `lt86102d` applies it within 500 ms. The page
  shows whether the local monitor has the picture now. Tested on the device (2026-12-07).
- **Two-factor login**: kvmd reads `/userdata/system/kvmd/totp.secret` at every login and, when it is not
  empty, takes the last 6 characters of the password as a code (RFC 6238, one step each way). The page
  (`twofa.py`, web socket only) makes a key with `secrets`, keeps one pending setup in memory (a new start
  replaces it, 10 minutes) and draws the QR code with `qrcode` (imported only there). `start` also gives an
  id that `confirm` sends back (another tab that started again makes it "Start again"); `confirm` checks
  the code itself and answers `wrong` without touching the helper; a right one runs `helpers/auth-apply
  totp-set` (key and code on stdin, which checks both again, refuses when it is already on and writes the
  file atomically for `kvmd` only). `totp-off` empties the file in place, but through sudo it first needs the current code on stdin (root on a shell of its own, with no `SUDO_UID`, is the one exception: the way back when the phone is lost). Root keeps the count of wrong codes in `kvmd/totp.wrong` (5 free, then waits of 30 s doubling to 300 s, across restarts and reboots; exit 4 is a wrong code, 5 a wait that compares nothing). Nothing restarts. Neither the key
  nor a code is logged. The TOTP is the standard library's in both places, so the tests run without
  `pyotp`.
- **SSH**: the keys that can log in (`/userdata/system/ssh/authorized_keys`, root's) and the switch, through
  `helpers/port-apply ssh`. A key is checked field by field (type, sizes; no options such as `command=`)
  before it is written, and only after the one-time code of the front screen is right for that key (`ssh request`, then `ssh add --id --code -` with the code on stdin; root over SSH adds without one); on needs a key, and removing the last key turns SSH off. `sshd` starts only while
  `/userdata/system/ssh/enabled` exists (`sshd.service.d/10-rm10.conf`); the development image clears that
  condition (`overlay-dev`, `90-dev.conf`) and keeps SSH on.
- **Serial console** (shown read only on the web page; changed on the front screen or over SSH): kvmd-otg's serial port with a root login prompt, through `helpers/port-apply`. It turns
  on only once root has a password (set over SSH with `passwd`, kept in `/userdata/system/root-passwd`);
  `kvmd-state` repeats it at boot. In the development image it is always on. Tested on the device.

## USB identity and EDID: not on the web

As on PiKVM, no page changes the USB identity (manufacturer, product, IDs, serial) or the EDID the computer
reads. An Identity page and its `port-apply usb` and `edid` commands existed from 2026-12-07 and were removed on
2026-12-13: a page that renames the USB device and the monitor would let anyone with the web login hide the
device from endpoint detection tools. Only root changes the USB identity, in kvmd's `override.yaml`
(`/etc/kvmd/override.yaml`, kept in `/userdata/system/kvmd`); `kvmd-state` erases the files the old page saved
(`usb-identity.json`, `usb-identity.yaml`, `edid-identity`) so updated devices return to the defaults. `lt86102d`
no longer reads an identity file; it still passes the loop-out monitor's name and colours to the computer.

## Virtual media switch

The front screen's Access screen turns the virtual drives on and off through `/api/extras/privacy/media` (screen
socket only, behind its PIN; the web page shows the state read only) and `helpers/port-apply media on|off`. Off
writes `/etc/kvmd/override.d/55-media.yaml` (`kvmd.msd.type: disabled`) and the flag
`/userdata/system/kvmd/media` (`0`), and rebuilds the gadget with `kvmd` stopped (stop `kvmd`, restart `kvmd-otg`, start `kvmd`, then restart `os-commit`, so an update trial waiting on it starts its health check over); if the restart fails, or the gadget does not match (root's `override.yaml` keeps the drive), the files go back and the helper refuses; `kvmd-state` repeats it at boot. On is the
default. Needs a device check.
