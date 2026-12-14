#!/bin/sh
# Create a reversible test bundle from the four upstream files pinned by os/package/kvmd.
set -eu
here=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd)
root=$(CDPATH='' cd -- "$here/../.." && pwd)
mod="$root/research/nv12/stream"
. "$root/config/brand.env"
: "${KVMD_SRC:?absolute path to kvmd at 8cde212d5dc7692154f24fa20d856ad186fbc44f}"
: "${ZSTD_SRC:?absolute path to Zstandard 1.5.7}"
: "${MPP_SRC:?absolute path to Rockchip MPP as in research/nv12/stream}"
: "${ZIG:=zig}"
out="${1:-$here/build}"
mkdir -p "$out/native" "$out/web" "$out/tree/web/share/js/kvm" "$out/tree/kvmd/apps/media"
tree="$out/tree"
for js in stream.js stream_media.js mouse.js; do
    cp "$KVMD_SRC/web/share/js/kvm/$js" "$tree/web/share/js/kvm/"
done
cp "$KVMD_SRC/kvmd/apps/media/server.py" "$tree/kvmd/apps/media/"
# Fail closed before applying the line-based patch to the pinned upstream revision.
python3 - "$tree" <<'CHECK'
import hashlib, sys
from pathlib import Path
for name, expected in {
    "kvmd/apps/media/server.py": "6f9509b1f8bdeacdb019cada51c7808e69d51f6cbe155db78b8c44687ef9b8d8",
    "web/share/js/kvm/mouse.js": "190c82dfc7d31d28997ab7cf9e515b036f31f97a87a239e4176a7015be8510b0",
    "web/share/js/kvm/stream.js": "31825113a10e7b765151e33deb01dfd1dfe7d75ade424c3382a592c88d83af2b",
    "web/share/js/kvm/stream_media.js": "80ad7ec10a0ce29082813f464841d9ab9bb342a76dcff29d33f6b13c954de9d8",
}.items():
    if hashlib.sha256((Path(sys.argv[1])/name).read_bytes()).hexdigest() != expected:
        raise SystemExit("Unexpected upstream file " + name)
CHECK
patch -s -d "$tree" -p1 < "$here/integration.patch"
for js in stream.js stream_media.js mouse.js; do
    sed "s/captured, PiKVM offline/captured, $BRAND_NAME offline/g; s/from PiKVM/from $BRAND_NAME/g; s/of PiKVM\./of $BRAND_NAME./g; s/on PiKVM/on $BRAND_NAME/g" \
        "$tree/web/share/js/kvm/$js" > "$out/web/$js"
done
cp "$tree/kvmd/apps/media/server.py" "$out/native/"
cp "$here/device/hybrid.py" "$mod/nvt.py" "$mod/video.py" "$out/native/"
cp "$here/web/hybrid.js" "$out/web/"
sh "$mod/build.sh"
"$ZIG" cc -target aarch64-linux-gnu.2.31 -O3 -fPIC -shared -s -I"$ZSTD_SRC/lib" \
    "$mod/tiles.c" "$here/device/motion.c" "$mod/build/zstd.o" -o "$out/native/tiles.so"
cp "$mod/build/venc.so" "$out/native/"
sh "$here/build-web.sh" "$out"
cp "$out/hybrid.wasm" "$out/web/"
cp "$mod/build/LICENSE.zstd" "$out/native/"

sh "$here/build-capture.sh" "$out"
