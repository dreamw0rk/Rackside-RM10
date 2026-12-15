#!/bin/bash
# Build against the RC2.4 media driver and the full kernel build tree.
set -euo pipefail
root=${1:?absolute path to built kernel}
bridge=$root/drivers/media/i2c/lt6911c.c
echo "99d1be4490321c2602ed7bf07f5254e9c62aeb54242131d70f51f3444499c4a5  $bridge" | sha256sum -c -
test "$(cat "$root/include/config/kernel.release")" = 6.12.69-rm10-slice1
test -s "$root/Module.symvers"
{ grep -E '^#include|^#define AVI_LEN' "$bridge"; sed -n '/^struct lt6911c_state {/,/^};/p' "$bridge"; } >lt_state.h
make ARCH=arm64 LOCALVERSION=-rm10-slice1 -C "$root" M="$PWD" modules
modinfo rm10_rgb.ko
