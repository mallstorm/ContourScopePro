#!/usr/bin/env bash
set -euo pipefail
PROJ="$(cd "$(dirname "$0")/.." && pwd)"
ENVROOT="${CONTOUR_OFFLINE_ENV:-/mnt/data/offline-build-runtime/APKForge-Offline-Dev-Linux-x86_64}"
source "$ENVROOT/env.sh"
APK="$PROJ/dist/ContourScopePro-0.39.0-alpha37-release.apk"
[[ -f "$APK" ]]
PACKAGES="$($ANDROID_HOME/cmdline-tools/latest/bin/apkanalyzer dex packages "$APK")"
for cls in \
  ms.contour.scope.SshClientActivity \
  ms.contour.scope.NativeFileClientActivity \
  ms.contour.scope.VncClientActivity \
  ms.contour.scope.SnmpClientActivity \
  ms.contour.scope.MqttClientActivity \
  ms.contour.scope.OnvifClientActivity \
  ms.contour.scope.DlnaBrowserActivity \
  com.jcraft.jsch.JSch; do
  grep -q "$cls" <<<"$PACKAGES" || { echo "MISSING $cls"; exit 1; }
done
grep -q 'StrictHostKeyChecking' "$PROJ/android-direct/src/ms/contour/scope/SshClientActivity.java"
grep -q 'AUTH TLS' "$PROJ/android-direct/src/ms/contour/scope/NativeFileClientActivity.java"
grep -q 'RFB 003.008' "$PROJ/android-direct/src/ms/contour/scope/VncClientActivity.java"
grep -q '0xA1' "$PROJ/android-direct/src/ms/contour/scope/SnmpClientActivity.java"
grep -q 'CONNACK' "$PROJ/android-direct/src/ms/contour/scope/MqttClientActivity.java"
grep -q 'GetStreamUri' "$PROJ/android-direct/src/ms/contour/scope/OnvifClientActivity.java"
grep -q 'BrowseDirectChildren' "$PROJ/android-direct/src/ms/contour/scope/DlnaBrowserActivity.java"
echo "Native protocol packaging contract PASS: classes and declared protocol primitives are present; real-device compatibility is not asserted"
