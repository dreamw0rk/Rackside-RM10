#!/bin/sh
set -eu
lab=$(cd "$(dirname "$0")" && pwd)
: "${ML_CLIENT:?}"
clang -Wall -Wextra -Werror -O2 -fsanitize=undefined -I"$ML_CLIENT/src" \
    "$lab/check_view.c" $(sdl2-config --cflags --libs) -framework Accelerate \
    -framework CoreVideo -o check_view
./check_view
