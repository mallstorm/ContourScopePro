#!/usr/bin/env bash
set -euo pipefail
PROJ="$(cd "$(dirname "$0")/.." && pwd)"
TMP="${TMPDIR:-/tmp}/contour-provider-test-$$"
mkdir -p "$TMP/src/ms/contour/scope/ipintel" "$TMP/classes"
trap 'rm -rf "$TMP"' EXIT
cp "$PROJ/android-direct/src/ms/contour/scope/ipintel/ProviderCore.java" "$TMP/src/ms/contour/scope/ipintel/ProviderCore.java"
cp "$PROJ/tests/provider-jvm/ProviderCoreHarness.java" "$TMP/src/ms/contour/scope/ipintel/ProviderCoreHarness.java"
javac -encoding UTF-8 -source 8 -target 8 -d "$TMP/classes" $(find "$TMP/src" -name '*.java')
java -cp "$TMP/classes" ms.contour.scope.ipintel.ProviderCoreHarness
