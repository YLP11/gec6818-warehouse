#!/bin/bash
set -e
ROOT=$(cd "$(dirname "$0")/.." && pwd)
CROSS=${CROSS:-/usr/local/arm/5.4.0/usr/bin/arm-linux-}
VER=2.28.9
DIR="$ROOT/build/mbedtls-$VER"
TAR="$ROOT/third_party/v$VER.tar.gz"

if [ ! -f "$DIR/library/libmbedtls.a" ]; then
    mkdir -p "$ROOT/build"
    if [ ! -d "$DIR" ]; then
        tar xzf "$TAR" -C "$ROOT/build"
    fi
    make -C "$DIR" clean >/dev/null 2>&1 || true
    make -C "$DIR" CC=${CROSS}gcc AR=${CROSS}ar RANLIB=${CROSS}ranlib lib
fi
