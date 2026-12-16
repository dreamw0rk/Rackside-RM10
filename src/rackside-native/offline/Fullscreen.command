#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
set -eu
cd "$(dirname "$0")"
echo 'Настоящий полноэкранный режим macOS. Примерно 100 секунд. Esc завершает тест.'
exec ./Run.command --size space --frames 540 --timing cachea23 basec23
