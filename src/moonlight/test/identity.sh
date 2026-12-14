#!/bin/sh
# Local synthetic test only. Never include generated identities in the repo.
set -eu
umask 077
mkdir -p build/private
cd build/private
for name in bench mac; do
    if [ ! -f "$name.key" ]; then
        openssl req -x509 -newkey rsa:2048 -nodes -days 2 -keyout "$name.key" -out "$name.crt" -subj "/CN=RM10-$name"
    fi
done
if [ ! -f token ]; then openssl rand -hex 32 > token; fi
