# SPDX-License-Identifier: AGPL-3.0-or-later
# Read-only device snapshot via a pinned SSH connection. Do not expose raw
# kernel messages, the pairing code, certificates or any screen contents.
set -eu
LC_ALL=C
emit_field() { printf '%s=%s\n' "$1" "$2"; }
read_field() { if [ -r "$2" ]; then emit_field "$1" "$(head -n 1 "$2")"; fi; }
kernel=$(uname -r)
if test -r /etc/prizma-daily-release && grep -qw prizma.daily /proc/cmdline; then
    if grep -qw prizma.hid-trial /proc/cmdline; then platform=trial
    elif grep -qw prizma.qemu-daily /proc/cmdline; then platform=lab
    elif grep -qw prizma.board=gl-rm10 /proc/cmdline; then platform=daily
    else exit 40; fi
    read_field release /etc/prizma-daily-release
elif [ "$kernel" = 6.12.69-rm10-slice1 ] && test -x /usr/libexec/rm10/os-slot; then
    platform=stock
else exit 40; fi
emit_field system "$platform"
emit_field kernel "$kernel"
read_field boot /proc/sys/kernel/random/boot_id
read_field temp /sys/class/thermal/thermal_zone0/temp
read_field uptime /proc/uptime
read_field cpu /proc/stat
read_field rx /sys/class/net/eth0/statistics/rx_bytes
read_field tx /sys/class/net/eth0/statistics/tx_bytes
read_field speed /sys/class/net/eth0/speed
read_field mac /sys/class/net/eth0/address
read_field usb /sys/class/udc/21500000.usb/state
read_field function /sys/class/udc/21500000.usb/function
read_field usb_speed /sys/class/udc/21500000.usb/current_speed
read_field screen /sys/class/graphics/fb0/virtual_size
read_field screen_bpp /sys/class/graphics/fb0/bits_per_pixel
read_field dsi /sys/class/drm/card0-DSI-1/status
read_field dsi_enabled /sys/class/drm/card0-DSI-1/enabled
read_field actual /sys/class/backlight/backlight/actual_brightness
read_field level /sys/class/backlight/backlight/brightness
read_field maximum /sys/class/backlight/backlight/max_brightness
read_field sensor /sys/bus/i2c/devices/5-0053/name
if grep -iq 'spd2010' /sys/class/input/input*/name 2>/dev/null; then emit_field touch 1; fi
awk '/^MemTotal:/{print "memory=" $2} /^MemAvailable:/{print "available=" $2}' /proc/meminfo
if test "$platform" = stock; then
    emit_field slot "$(/usr/libexec/rm10/os-slot status |head -1)"
    services='kvmd rm10-moonlight rm10-ml-demand rm10-screen'
    if test -w /sys/class/backlight/backlight/brightness; then emit_field light_control 1; fi
    latest=$(dmesg | grep -i 'LT6911C.*Format_change: New format:' | tail -1)
    emit_field last_mode "${latest##*format: }"
    if test -e /proc/rkisp-vir0; then
        awk '/^Input .* Size:/{for(i=1;i<=NF;i++) if($i~/^Size:/){sub("Size:","",$i);print "last_input=" $i;exit}}' /proc/rkisp-vir0
    fi
else
    services='prizma-stream-hw prizma-input prizma-wide prizma-video-guard'
    if test -x /usr/bin/prizma-panel; then
        services="$services prizma-panel"
        emit_field restarts "$(systemctl show -p NRestarts --value prizma-panel 2>/dev/null || true)"
        if test -f /run/prizma-panel/status && test ! -L /run/prizma-panel/status; then
            read_field front /run/prizma-panel/status
        fi
    fi
    if test -x /usr/sbin/prizma-slot; then emit_field slot "$(prizma-slot status 2>/dev/null || true)"; fi
    emit_field profile "$(prizma-display status 2>/dev/null || true)"
    emit_field guard "$(prizma-display guard 2>/dev/null || true)"
    emit_field input "$(prizma-input status 2>/dev/null || true)"
    if test -S /run/prizma-stream/owner.sock; then
        # Retain only the lock bit. Never forward the local confirmation token.
        if test -x /usr/bin/prizma-panel; then
            printf 'front\n' | /usr/bin/prizma-stream --owner 2>/dev/null |
                awk 'NF==4 && $1=="front" && ($2=="locked" || $2=="open") {print "privacy=" $2;exit}'
        fi
        emit_field video "$(prizma-owner video 2>/dev/null || true)"
        emit_field paired "$(prizma-owner list 2>/dev/null || true)"
        emit_field ticket "$(prizma-owner pending 2>/dev/null || true)"
        if grep -q 'media limit' /usr/bin/prizma-owner; then emit_field limit_support 1; fi
    fi
fi
for name in $services; do
    emit_field "service.$name" "$(systemctl is-active "$name" 2>/dev/null || true)"
done
