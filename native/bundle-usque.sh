#!/usr/bin/env bash
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
WORK=$(mktemp -d "${RUNNER_TEMP:-${TMPDIR:-/tmp}}/contour-usque.XXXXXXXX")
trap 'rm -rf -- "$WORK"' EXIT
archive="$WORK/usque.zip"
curl --fail --location --retry 3 --retry-delay 2 \
    'https://github.com/Diniboy1123/usque/releases/download/v5.0.0/usque_5.0.0_android_arm64.zip' -o "$archive"
echo "de7de253e0446fd74e74f6b434db12e37ccbf72384e29a763921b228b81e9e9a  $archive" | sha256sum -c -
unzip -p "$archive" usque > "$WORK/usque"
echo "23eea18dff2667940f36e9344cbfa67e385f4de29e81afab995372c5dc2de3f0  $WORK/usque" | sha256sum -c -
readelf -h "$WORK/usque" | grep -q 'AArch64'
readelf -h "$WORK/usque" | grep -q 'Position-Independent Executable'
install -m 755 "$WORK/usque" "$ROOT/app/src/main/jniLibs/arm64-v8a/libusque_exec.so"
echo 'Bundled pinned usque v5.0.0 MASQUE Android ARM64; archive and ELF checksums verified'
