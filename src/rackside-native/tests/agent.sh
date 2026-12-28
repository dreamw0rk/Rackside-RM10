#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Pure fixture. Only the public Moonlight headers are needed. No Moonlight
# library, user profile, network, USB hardware, desktop capture or agents.
set -euo pipefail
ulimit -c 0
cd "$(dirname "$0")/.."
: "${ML_CLIENT:?Set ML_CLIENT to the pinned moonlight-common-c checkout}"
# In a per-user system temporary directory macOS can deny the Vision
# service access to the test bundle. Keep only the app in the build tree.
out="${OUT:-$HOME/Library/Caches/local.mindw0rk.Prizma/build}"
mkdir -p "$out"
tmp=$(mktemp -d "$out/agent.XXXXXXXX")
trap 'rm -rf "$tmp"' EXIT
app="$tmp/Fixture.app"
mkdir -p "$app/Contents/"{Helpers,MacOS}
cp Info.plist "$app/Contents/"
plutil -replace CFBundleIdentifier -string local.prizma.test.nohid "$app/Contents/Info.plist"
flags=(-O2 -Wall -Wextra -Werror -Wno-unused-parameter -fobjc-arc -fblocks -DPZ_AGENT_FIXTURE=1 -I. -I"$ML_CLIENT/src")
helper="$app/Contents/Helpers/prizma-mcp"
clang "${flags[@]}" agent/Stdio.m agent/Tools.m -framework Foundation -framework Security -o "$helper"
codesign --force --sign - --identifier local.prizma.test.stdio "$helper"
clang "${flags[@]}" tests/AgentHost.m Input.m KeyboardTools.m agent/{Tools,Channel,Session}.m \
  -framework Cocoa -framework Vision -framework CoreText -framework CoreImage -framework ImageIO -framework CoreVideo -framework QuartzCore -framework Security \
  -o "$app/Contents/MacOS/Prizma"
codesign --force --sign - "$app"
codesign --verify --strict --deep "$app"
if nm -u "$app/Contents/MacOS/Prizma" | grep -q 'LiSend'; then exit 1; fi
python3 -IB tests/agent_check.py "$app"
if [[ -n "${PRIZMA_SDK_PYTHON:-}" ]]; then
    "$PRIZMA_SDK_PYTHON" -IB tests/mcp_sdk_check.py "$app"
fi
