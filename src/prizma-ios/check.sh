#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail
cd "$(dirname "$0")"
build=$(mktemp -d)
trap 'rm -rf "$build"' EXIT
plutil -lint Info.plist PrivacyInfo.xcprivacy
xcrun --sdk macosx clang -fobjc-arc -I. -I../rackside-native -Wall -Werror \
    Tests/Portable.m MobileProfile.m -framework CoreGraphics -framework Foundation -framework Security -o "$build/test"
"$build/test"
