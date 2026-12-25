#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# An isolated test bundle. The production SSH class is replaced before launch.
set -euo pipefail
cd "$(dirname "$0")/.."
out=${OUT:-"$HOME/Library/Caches/local.mindw0rk.Prizma/build"}
admin=${PRIZMA_ADMIN_SRC:-"$PWD/../../../Prizma-Web/admin"}
s=$(mktemp -d "$out/device.XXXXXXXX")
fixture="$s/Fixture.app/Contents"
mkdir -p "$fixture/"{MacOS,Resources} "$s/home/Library/Application Support/Prizma Admin"
cp Info.plist "$fixture/"
plutil -replace CFBundleIdentifier -string local.mindw0rk.Prizma.DeviceFixture "$fixture/Info.plist"
cp -R "$out/Prizma.app/Contents/Resources/panel" "$fixture/Resources/"
python3 -IB - "$admin/tests" "$fixture/Resources/panel" <<'PY'
from pathlib import Path
import sys
sys.path.insert(0,sys.argv[1])
from test_admin import FRONT, ID
sample = (FRONT.replace('2Q.12 hw15','2Q.16 hw17').replace('system=trial','system=daily')
          .replace('limit_kbps=25000','limit_kbps=150000 max_kbps=150000 target_kbps=150000')
          .replace('profile=online60','profile=online5994').replace(ID,'MacBook')
          .replace('observer=locked','observer=locked mode=2304x1440 rate_mhz=59940 path=dvbm client=control')
          .replace('45.1 10.3','4275.1 10.3')+
          'memory=1024000\navailable=742400\nspeed=1000\nslot=running=E\nusb=configured\n')
panel=Path(sys.argv[2])
# Use only the disposable fixture support directory, without changing WebKit's own home.
script=panel/'device_bridge.py'
text=script.read_text()
assert 'SUPPORT = Path.home()' in text
script.write_text(text.replace('SUPPORT = Path.home()', 'SUPPORT = Path.cwd() / "home"'))
with (panel/'device.py').open('a') as f:
    f.write("""
class SSH:
    def __init__(self, host, key, known):
        assert host=='192.168.50.12' and key=='test' and known=='fixture'
    def __call__(self, script):
        assert script==READ
        return """+repr(sample)+"\n")
PY
echo '{"address":"192.168.50.12","identity":"test","known_hosts":"fixture"}' > "$s/home/Library/Application Support/Prizma Admin/device.json"
clang -fobjc-arc -fblocks -Wall -Werror -I. tests/device_window.m DevicePane.m -framework Cocoa -framework WebKit -o "$fixture/MacOS/Prizma"
codesign --force --sign - "$s/Fixture.app"
cd "$s"
echo "Using $s"
"$fixture/MacOS/Prizma"
