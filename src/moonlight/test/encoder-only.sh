#!/bin/bash
# Run as kvmd in a short-lived RAM directory. No video stream leaves the board.
set -euo pipefail
if [[ $# != 5 || ! "$1" =~ ^[a-zA-Z0-9][.a-zA-Z0-9-]*$ ||
      ! "$4" =~ ^(whole|join|pipe-whole|pipe-join|pipe-early)$ || ! "$5" =~ ^[1-9][0-9]{1,3}$ ]]; then
    echo "Usage: $0 HOST SSH_IDENTITY KNOWN_HOSTS whole|join|pipe-whole|pipe-join|pipe-early FRAME_COUNT" >&2
    exit 2
fi
(( $5 >= 60 && $5 <= 3600 )) || exit 2
root=$(cd "$(dirname "$0")/.." && pwd)
script=encoder_only.py
mode=$4
if [[ "$mode" == pipe-* ]]; then
    (( $5 >= 300 )) || { echo "pipe tests need at least 300 frames" >&2; exit 2; }
    script=pipe_receiver.py
    mode=${mode#pipe-}
fi
export COPYFILE_DISABLE=1
# Do not touch the running capture or stop a client. encoder_only.py refuses a
# busy encoder. The pipe receiver has the same guard. All transferred files are public code or synthetic fixtures.
tar -cf - -C "$root/test" pattern.py encoder_only.py pipe_receiver.py \
    -C "$root/../direct-hybrid/tests" native.py \
    -C "$root/build" draw.so qhd.nv12 \
    -C "$root/build/native" pipeline.so |
    ssh -T -o BatchMode=yes -o ClearAllForwardings=yes -o ForwardAgent=no \
        -o IdentitiesOnly=yes -i "$2" -o "UserKnownHostsFile=$3" \
        -o StrictHostKeyChecking=yes -o ConnectTimeout=5 "root@$1" "
        set -eu
        umask 077
        t=\$(mktemp -d /run/encoder-only.XXXXXXXX)
        cd \"\$t\"
        trap 'rm -rf -- \"\$t\"' EXIT
        tar -xf -
        chmod 755 .
        chmod 644 *
        mkdir out
        cd out
        ln -s ../draw.so .
        ln -s ../qhd.nv12 .
        ln -s ../pipeline.so .
        chown kvmd:kvmd .
        systemd-run --wait --pipe --collect --quiet --uid=kvmd --gid=kvmd \
            --working-directory=\"\$PWD\" -p NoNewPrivileges=yes -p PrivateNetwork=yes \
            -p RuntimeMaxSec=150 -p UMask=0077 -E PYTHONDONTWRITEBYTECODE=1 \
            /usr/bin/python3 ../$script $mode --frames $5 </dev/null"
