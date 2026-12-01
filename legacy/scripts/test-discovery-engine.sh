#!/usr/bin/env bash
set -euo pipefail
PROJ="$(cd "$(dirname "$0")/.." && pwd)"
ENVROOT="${CONTOUR_OFFLINE_ENV:-/mnt/data/offline-build-runtime/APKForge-Offline-Dev-Linux-x86_64}"
source "$ENVROOT/env.sh"
TMP="$(mktemp -d /tmp/contour-discovery-test-XXXX)"
trap 'rm -rf "$TMP"' EXIT
mkdir -p "$TMP/src/ms/contour/scope" "$TMP/src/android/content" "$TMP/src/android/net/wifi" "$TMP/classes"
cp "$PROJ/android-direct/src/ms/contour/scope/NetworkDiscoveryEngine.java" "$TMP/src/ms/contour/scope/"
cp "$PROJ/android-direct/src/ms/contour/scope/MdnsPacketParser.java" "$TMP/src/ms/contour/scope/"
cp -a "$PROJ/tests/discovery-jvm/." "$TMP/src/"
"$JAVA_HOME/bin/javac" -encoding UTF-8 -source 8 -target 8 -d "$TMP/classes" $(find "$TMP/src" -name '*.java' -print)
"$JAVA_HOME/bin/java" -cp "$TMP/classes" ms.contour.scope.DiscoveryHarness
