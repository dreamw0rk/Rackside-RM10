#!/bin/sh
# RC2.4 only. Run manually in the root-owned tmpfs after preparing the files.
set -eu
umask 077
cd /run/rm10-rgb-lab
test "$(stat -f -c %T .)" = tmpfs
test "$(stat -c %u:%a .)" = 0:711
test "$(id -u)" = 0
case "${1-}" in
  probe) mode=markers ;;
  stream|dma|dma444) mode=markers ;;
  desktop) mode=desktop ;;
  *) echo "Select probe, stream, dma, dma444 or desktop" >&2;exit 2;;
esac
for f in /run/rm10-moonlight/state/hdmi.lease /run/rm10-moonlight/isp-owner \
         /sys/module/rm10_rgb bench-home lab-server lt-dirty needs-lock moon-stopped module-in-use \
         rail-profile single-open measure-moonlight rgb-mode rgb-swap;do
    test ! -e "$f" && test ! -L "$f" || exit 1
done
for f in manifest grab probe sender rm10_rgb.ko lab.py chart.py lt_read.py sync444.py;do
    test -f "$f"
    test ! -L "$f"
    test "$(stat -c %u "$f")" = 0
    if test "$f" != manifest;then
        grep -Fq "  $f" manifest
    fi
done
sha256sum -c manifest
case "$1" in
  dma|dma444)
    case "${RM10_MPP_ORDER:-rgb}" in
      rgb) ;;
      bgr) touch rgb-swap ;;
      *) echo "Unknown MPP color order" >&2;exit 2 ;;
    esac
    printf '%s\n' "$1" >rgb-mode ;;
esac
printf '22\n' >rail-profile
if test "$1" != probe;then touch single-open measure-moonlight;fi
systemd-run --quiet --collect --unit rm10-rgb-recover --on-active=115s \
    --timer-property=AccuracySec=1s --property=LimitCORE=0 \
    /usr/bin/python3 -I -B /run/rm10-rgb-lab/lab.py restore
rc=0
systemd-run --quiet --collect --unit rm10-rgb-lab --wait --pipe \
    --property=LimitCORE=0 --property=RuntimeMaxSec=100 \
    /usr/bin/python3 -I -B /run/rm10-rgb-lab/lab.py "$mode" || rc=$?
# Return the test status. Leave the independent timer armed on any recovery failure.
for f in /sys/module/rm10_rgb bench-home lab-server lt-dirty needs-lock moon-stopped module-in-use \
         /run/systemd/system/lt86102d.service.d/99-rm10-rgbtest.conf;do test ! -e "$f";done
for unit in lt86102d rm10-moonlight rm10-isp rm10-ml-demand;do systemctl is-active --quiet "$unit";done
/usr/libexec/rm10/hevc/moonlight status
v4l2-ctl -d /dev/v4l-subdev2 --get-subdev-fmt pad=0 --query-dv-timings
test -e /run/rm10-moonlight/early
systemctl stop rm10-rgb-recover.timer
exit "$rc"
