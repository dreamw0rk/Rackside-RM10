#!/bin/sh
set -eu
# Pass a compiler for AArch64 Linux. The workstation build uses
# zig cc -target aarch64-linux-musl as the leading arguments.
if [ "$#" -eq 0 ]; then set -- aarch64-linux-gnu-gcc; fi
"$@" -O2 -Wall -Wextra -Werror -static -s grab.c -o grab
