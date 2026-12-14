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
build_arm() {
    if [ "${BUILD_STD:-0}" = 1 ]; then
        set -- -Z build-std=std,panic_abort "$@"
        export RUSTC_BOOTSTRAP=1
    fi
    cargo build --locked --release --target aarch64-unknown-linux-gnu "$@"
}
release="$CARGO_TARGET_DIR/aarch64-unknown-linux-gnu/release"
(build_arm --bin rm10-moonlight)
cp "$release/rm10-moonlight" build/rm10-moonlight
# Both benchmark binaries and the candidate server stay separate from deploy.py.
if [ "${PROFILE_PACKETS:-0}" = 1 ]; then
    (
        build_arm --example packet_cost
        cp "$release/examples/packet_cost" build/packet-baseline
        export CARGO_TARGET_AARCH64_UNKNOWN_LINUX_GNU_RUSTFLAGS="--cfg aes_armv8 --cfg polyval_armv8"
        build_arm --example packet_cost --bin rm10-moonlight
        cp "$release/examples/packet_cost" build/packet-accelerated
        cp "$release/rm10-moonlight" build/rm10-moonlight-arm-crypto
    )
fi
python3 capture.py
"$ZIG" cc -target aarch64-linux-gnu.2.31 -O3 -shared -fPIC -s test/draw.c -o build/draw.so
"$ZIG" cc -target aarch64-linux-gnu.2.31 -O2 -s ../lt86102d/lt86102d.c -o build/lt86102d
