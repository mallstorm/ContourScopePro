#!/usr/bin/env bash
# Pinned Guardian Project Android executable. The release AAR was checked
# against the detached signature by the published Guardian signing key.
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
VERSION=0.4.9.18.1
AAR_SHA=85083f2e4dcffdda46849b10cda81cbfaf7e484fb0fad3c23b91ee5f7c9ab061
TOR_SHA=2b75a5d76ee5baa739c1cf507252ce04f81d39fb3128117cf02e3c110598378e
WORK=$(mktemp -d "${RUNNER_TEMP:-${TMPDIR:-/tmp}}/contour-tor.XXXXXXXX")
trap 'rm -rf -- "$WORK"' EXIT
if [[ $# == 1 ]]; then
    cp -- "$1" "$WORK/tor.aar"
else
    curl --fail --silent --show-error --location --retry 4 --connect-timeout 15 --max-time 180 \
      "https://raw.githubusercontent.com/guardianproject/gpmaven/master/info/guardianproject/tor-android/$VERSION/tor-android-$VERSION.aar" -o "$WORK/tor.aar"
fi
echo "$AAR_SHA  $WORK/tor.aar" | sha256sum -c -
unzip -p "$WORK/tor.aar" jni/arm64-v8a/libtor.so > "$WORK/libtor.so"
echo "$TOR_SHA  $WORK/libtor.so" | sha256sum -c -
readelf -h "$WORK/libtor.so" | grep 'AArch64'
readelf -lW "$WORK/libtor.so" | grep '/system/bin/linker64'
test "$(readelf -h "$WORK/libtor.so" | awk '/Entry point address:/ {print $NF}')" != 0x0
readelf -lW "$WORK/libtor.so" | awk '/ LOAD / && $NF != "0x4000" {bad=1} END {exit bad}'
strings "$WORK/libtor.so" > "$WORK/tor-strings"
grep -Fxq 'tor 0.4.9.18' "$WORK/tor-strings"
install -m 755 "$WORK/libtor.so" "$ROOT/app/src/main/jniLibs/arm64-v8a/libtor.so"
echo "Tor 0.4.9.18 Android arm64-v8a: SHA-256 $TOR_SHA"
