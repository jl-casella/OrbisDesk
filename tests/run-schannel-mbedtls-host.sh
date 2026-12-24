#!/usr/bin/env bash
# Compile the real adapter against configured Wine headers and ASan/UBSan Mbed TLS.
# Usage: bash tests/run-schannel-mbedtls-host.sh WINE_SOURCE WINE_BUILD MBEDTLS_SOURCE MBEDTLS_BUILD OUTPUT
# Configure MBEDTLS_BUILD with default features (including server/FS support),
# -DENABLE_TESTING=OFF -DENABLE_PROGRAMS=OFF -DCMAKE_C_COMPILER=clang
# and -DCMAKE_C_FLAGS='-fsanitize=address,undefined -fno-omit-frame-pointer'.
set -euo pipefail
wine_source=$(realpath "$1")
wine_build=$(realpath "$2")
mbed_source=$(realpath "$3")
mbed_build=$(realpath "$4")
mkdir -p "$5"
output=$(realpath "$5")
root=$(cd "$(dirname "$0")/.." && pwd)
clang -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer \
    -D__WINESRC__ -DWINE_UNIX_LIB \
    -I"$wine_build/include" -I"$wine_source/include" -I"$wine_source/dlls/secur32" \
    -I"$mbed_source/include" "$root/tests/schannel_mbedtls_host.c" \
    "$mbed_build/library/libmbedtls.a" "$mbed_build/library/libmbedx509.a" \
    "$mbed_build/library/libmbedcrypto.a" -lpthread -o "$output/tls-host"
openssl req -x509 -newkey rsa:2048 -nodes -keyout "$output/key.pem" \
    -out "$output/cert.pem" -subj /CN=localhost -days 1 > "$output/certificate.log" 2>&1
ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=halt_on_error=1 \
    timeout 30 "$output/tls-host" "$output/cert.pem" "$output/key.pem"
