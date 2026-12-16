#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
set -eu
cd "$(dirname "$0")"
export PATH="/opt/homebrew/bin:/usr/local/bin:$PATH"
out="$HOME/Library/Logs/Rackside Bench 0.10/$(date +%Y%m%d-%H%M%S)"
echo 'Rackside Bench 0.10 • 2304×1440 • HEVC + Adaptive 4:2:2'
if [ "$#" = 0 ]; then
  echo 'Сравниваю 0.4 и прогноз Metal без опроса NSScreen. Потребуется около 100 секунд.'
  echo 'Оставьте дисплей включённым. Для остановки нажмите Control+C.'
fi
exec /usr/bin/caffeinate -d python3 -IB benchmark.py --out "$out" "$@"
