#!/bin/sh
# Run after building Direct Hybrid as described in ../direct-hybrid/README.md.
set -eu
cd "$(dirname "$0")"
: "${ZIG:=zig}"
: "${RM10_LIB:?ARM64 libraries for Direct Hybrid plus libopus.so}"
: "${MOONCRATER_CRATE:=$PWD/build/mooncrater.crate}"
export ZIG RM10_LIB
mkdir -p build/lib
if ! test -f "$MOONCRATER_CRATE"; then
    curl --fail --silent --show-error --location https://static.crates.io/crates/mooncrater/mooncrater-0.1.0.crate -o "$MOONCRATER_CRATE"
fi
python3 prepare.py "$MOONCRATER_CRATE"
cp -L "$RM10_LIB/libopus.so" build/lib/libopus.so
export LIBOPUS_NO_PKG=1 LIBOPUS_LIB_DIR="$PWD/build"
export CARGO_TARGET_AARCH64_UNKNOWN_LINUX_GNU_LINKER="$PWD/zig-cc"
export CC_aarch64_unknown_linux_gnu="$PWD/zig-cc" AR_aarch64_unknown_linux_gnu="$PWD/zig-ar"
export CFLAGS_aarch64_unknown_linux_gnu=-O2
export CARGO_TARGET_DIR="${CARGO_TARGET_DIR:-$PWD/target}"
# Homebrew rustc has rust-src but no cross std. A preinstalled rustup target
# also works with the default, stable build below.
if [ "${BUILD_STD:-0}" = 1 ]; then
    RUSTC_BOOTSTRAP=1 cargo build --locked --release -Z build-std=std,panic_abort --target aarch64-unknown-linux-gnu
else
    cargo build --locked --release --target aarch64-unknown-linux-gnu
fi
cp "$CARGO_TARGET_DIR/aarch64-unknown-linux-gnu/release/rm10-moonlight" build/rm10-moonlight
python3 capture.py
"$ZIG" cc -target aarch64-linux-gnu.2.31 -O3 -shared -fPIC -s test/draw.c -o build/draw.so
"$ZIG" cc -target aarch64-linux-gnu.2.31 -O2 -s ../lt86102d/lt86102d.c -o build/lt86102d
