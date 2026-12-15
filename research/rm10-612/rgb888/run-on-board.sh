#!/bin/sh
# Run only in the lab directory after the owner has finished preparation.
set -eu
cd /run/rm10-rgb-lab
case "${1-}" in edid|edid-relock|manual) ;; *) echo 'Expected edid, edid-relock or manual' >&2;exit 2;; esac
test "$(stat -f -c %T .)" = tmpfs
test "$(stat -c %u .)" = 0
test ! -e /run/rm10-moonlight/state/hdmi.lease
test ! -e /run/rm10-moonlight/isp-owner
sha256sum -c manifest
systemd-run --quiet --collect --unit rm10-rgb-recover --on-active=135s \
    --timer-property=AccuracySec=1s --property=LimitCORE=0 \
    /usr/bin/python3 -I -B /run/rm10-rgb-lab/lab.py restore
systemd-run --quiet --collect --unit rm10-rgb-lab --wait --pipe \
    --property=LimitCORE=0 --property=RuntimeMaxSec=115 \
    /usr/bin/python3 -I -B /run/rm10-rgb-lab/lab.py "$1"
