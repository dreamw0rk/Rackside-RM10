#!/bin/sh
# Requires an idle, staged lab RM10. Leaves services, launchers and firmware alone.
set -eu
lab=$(cd "$(dirname "$0")" && pwd)
: "${RM10_HOST:?}" "${RM10_KEY:?}" "${RM10_KNOWN_HOSTS:?}"
run_probe() {
  python3 -B "$lab/run.py" "$RM10_HOST" "$@" --identity "$RM10_KEY" --known-hosts "$RM10_KNOWN_HOSTS"
}
run_probe 0 soloA
run_probe 1 serialA
run_probe 2 parallelA
run_probe 2 fastParallel --burst --frames 240
run_probe 0 fastSolo --burst --frames 240
run_probe 1 fastSerial --burst --frames 240
run_probe 2 parallelB
run_probe 1 serialB
run_probe 0 soloB
run_ring() {
  run_probe "$@" --ring --frames 300
}
run_ring 0 ring0
run_ring 2 ring2
run_ring 1 ring1
run_ring 0 max0 --burst
run_ring 2 max2 --burst
run_ring 1 max1 --burst
run_ring 2 ring2b
run_ring 0 ring0b
python3 -B "$lab/report.py"
