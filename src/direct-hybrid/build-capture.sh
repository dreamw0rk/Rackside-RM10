#!/bin/sh
# Cross-link a private RM10 executable against the board's existing shared libraries.
set -eu
here=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd)
root="$here/../.."
tiles="$root/research/nv12/stream"
out=${1:-$here/build}
mkdir -p "$out"
src=$(mktemp -d "$out/capture.XXXXXX")
trap 'rm -rf "$src"' EXIT
: "${USTREAMER_SRC:?clean uStreamer source at 922590b3bd40f5db9e60389f257a78c6ebaddfe8}"
: "${RM10_LIB:?directory with the target shared libraries}"
: "${ZIG:=zig}"
mkdir -p "$src/src" "$src/include/bsd" "$src/include/systemd" "$out/native"
cp -R "$USTREAMER_SRC/src/" "$src/src/"
for p in "$root"/patches/ustreamer/*.patch; do
    patch -s -f -p1 -d "$src" < "$p"
done
# Only these public systemd and libbsd declarations are used.
printf '%s\n' '#define SD_LISTEN_FDS_START 3' 'int sd_listen_fds(int);' > "$src/include/systemd/sd-daemon.h"
printf '%s\n' '#include <unistd.h>' 'void setproctitle_init(int, char **, char **);' 'void setproctitle(const char *, ...);' > "$src/include/bsd/unistd.h"
ln -s "$MPP_SRC/inc" "$src/include/rockchip"
# This small patch has zero lines of context. Check the complete input first.
python3 - "$src/src/ustreamer/stream.c" <<'CHECK'
from pathlib import Path
import hashlib, sys
if hashlib.sha256(Path(sys.argv[1]).read_bytes()).hexdigest() != "18d148ee8ac99b27d14937a1d0d6fedaf6c1227c195929d37842444b51252dbe":
    raise SystemExit("Unexpected patched uStreamer source")
CHECK
patch -s -f -p1 -d "$src" < "$here/capture.patch"
s="$src/src"
"$ZIG" cc -target aarch64-linux-gnu.2.31 -O3 -UNDEBUG -std=gnu17 -D_GNU_SOURCE -s -fPIE -pie \
    -ffile-prefix-map="$src"=ustreamer -ffile-prefix-map="$here/device"=hybrid \
    -ffile-prefix-map="$MPP_SRC"=mpp -ffile-prefix-map="$tiles"=tiles \
    -DMK_WITH_PTHREAD_NP -DMK_WITH_SYSTEMD -DMK_WITH_PDEATHSIG -DMK_WITH_SETPROCTITLE \
    -DMK_WITH_MPP -DWITH_MPP -DWITH_PTHREAD_NP -DWITH_SYSTEMD -DWITH_PDEATHSIG -DWITH_SETPROCTITLE \
    -I"$src/include" -I"${JPEG_INCLUDE:-/opt/homebrew/opt/jpeg-turbo/include}" \
    -I"${EVENT_INCLUDE:-/opt/homebrew/opt/libevent/include}" -I"$MPP_SRC/inc" -I"$s" \
    -I"$tiles" -I"$ZSTD_SRC/lib" -I"$here/device" \
    "$s"/libs/*.c "$s"/ustreamer/*.c "$s"/ustreamer/http/*.c "$s"/ustreamer/http/systemd/*.c \
    "$s"/ustreamer/data/*.c "$s"/ustreamer/encoders/cpu/*.c "$s"/ustreamer/encoders/hw/*.c \
    "$here/device/pipeline.c" "$tiles/build/zstd.o" \
    "$RM10_LIB"/libevent.so "$RM10_LIB"/libevent_pthreads.so "$RM10_LIB"/libjpeg.so \
    "$RM10_LIB"/librockchip_mpp.so "$RM10_LIB"/libbsd.so.0 "$RM10_LIB"/libsystemd.so \
    "$RM10_LIB"/libz.so -pthread -lm -lrt -o "$out/native/ustreamer"

"$ZIG" cc -target aarch64-linux-gnu.2.31 -O3 -fPIC -shared -s -I"$ZSTD_SRC/lib" \
    -I"$MPP_SRC/inc" -I"$tiles" "$here/device/pipeline.c" "$tiles/build/zstd.o" -pthread -o "$out/native/pipeline.so"
