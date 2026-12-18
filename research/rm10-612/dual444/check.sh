#!/bin/bash
# Apple Silicon. Work in a new scratch directory. No network or device access.
set -euo pipefail
lab=$(cd "$(dirname "$0")" && pwd)
base="$lab/../dual422"
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
cd "$out"
for t in markers planes desktop lease4;do
    clang -O2 -Wall -Wextra -Werror -I"$base" -fsanitize=address,undefined \
        "$lab/test-$t.c" -o "test-$t"
    "./test-$t"
done
for t in markers planes;do
    clang -O2 -Wall -Wextra -Werror -DRM10_WIDE444 -I"$base" -fsanitize=address,undefined \
        "$lab/test-$t.c" -o "wide-$t"
    "./wide-$t"
done
clang -O2 -Wall -Wextra -Werror -fsanitize=thread "$lab/test-queue.c" -o test-queue
./test-queue
clang -O2 -DRM10_ASYNC444 -Wall -Wextra -Werror -fsanitize=thread "$lab/test-queue.c" -o test-queue-async
./test-queue-async
clang -O2 -DRM10_ASYNC444 -Wall -Wextra -Werror -fsanitize=address,undefined \
    "$lab/chroma/test-burst.c" -o chroma-burst
./chroma-burst
for t in hold compare solid;do
    clang -O2 -DRM10_WIDE444 -Wall -Wextra -Werror -fsanitize=address,undefined \
        "$lab/chroma/test-$t.c" -o "chroma-$t"
    "./chroma-$t"
done
for t in check check_sei test-grid;do
    clang -O3 -Wall -Wextra -Werror -fsanitize=address,undefined "$base/$t.c" -o "$t"
    "./$t"
done
(cd "$lab"; python3 -B -m unittest -q test_sync444 test_dma)
(cd "$lab/../rgb888"; python3 -B -m unittest -q test_rgb)
