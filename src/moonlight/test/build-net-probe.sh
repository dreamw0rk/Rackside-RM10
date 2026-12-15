#!/bin/sh
# Build in a separate private directory. Keep the usual probe and client tree intact.
set -eu
: "${ML_CLIENT:?pinned moonlight-common-c source required}"
test "$(uname -s)" = Darwin
test -d build && test ! -e build/probe.dylib || exit 1
lab=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cp -R "$ML_CLIENT" "$tmp/client"
export ML_CLIENT="$tmp/client" ML_CMAKE="$tmp/cmake"
cp "$lab/net-timestamps.h" "$ML_CLIENT/src/"
python3 - "$ML_CLIENT/src/VideoStream.c" <<'PY'
from pathlib import Path
import sys,hashlib
p=Path(sys.argv[1])
if hashlib.sha256(p.read_bytes()).hexdigest()!="55349babffe26f041478fee435854c7f84f976e0e1e68c81af01ef83cbd009f3":
    raise SystemExit("Expected moonlight-common-c 268247a VideoStream.c")
s=p.read_text()
a=s.index("        err = recvUdpSocket(rtpSocket,")
b=s.index("        if (err < 0)",a)
s=s[:a]+"""        err = net_receive(rtpSocket, encrypted ? encryptedBuffer : buffer, receiveSize, useSelect);
"""+s[b:]
s=s.replace("// Receive thread proc",'#include "net-timestamps.h"\n// Receive thread proc')
s=s.replace("    waitingForVideoMs = 0;","    net_init(rtpSocket);\n    waitingForVideoMs = 0;")
s=s.replace("        queueStatus = RtpvAddPacket","        if (encrypted) net_record(packet,err);\n        queueStatus = RtpvAddPacket")
s=s.replace("    if (encryptedBuffer != NULL) {","    net_finish();\n    if (encryptedBuffer != NULL) {")
p.write_text(s)
PY
mkdir -p "$tmp/probe/test" "$tmp/probe/build"
cp "$lab/probe.c" "$tmp/probe/test/"
(cd "$tmp/probe" && sh "$lab/build-probe.sh")
cp "$tmp/probe/build/probe.dylib" build/
