#!/usr/bin/env bash
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
PIN=b21389865ed69ba01e81c1521965c27832a33cf9
CORE='v1.260327.1-0.20260728075948-5ca6f4b7d4dc'
WORK=$(mktemp -d "${RUNNER_TEMP:-${TMPDIR:-/tmp}}/contour-xray.XXXXXXXX")
# The scratch directory is newly created by mktemp; only that directory is removed.
trap 'rm -rf -- "$WORK"' EXIT
export GOFLAGS="${GOFLAGS:-} -buildvcs=false"
git clone -q https://github.com/2dust/AndroidLibXrayLite "$WORK/source"
git -C "$WORK/source" checkout --detach "$PIN"
test "$(git -C "$WORK/source" rev-parse HEAD)" = "$PIN"
cp "$ROOT"/native/xray-hot/*.go "$WORK/source/"
cp -r "$ROOT"/native/xray-hot/testdata "$WORK/source/"
cd "$WORK/source"
test "$(go list -m -f '{{.Version}}' github.com/xtls/xray-core)" = "$CORE"
go test -ldflags=-checklinkname=0 -run 'Hot|Shared|Plan' -v ./ | tee "$ROOT/go-xray-tests.log"
go test -ldflags=-checklinkname=0 -run 'TestHotChangesLeaveOtherConnectionsAlone|TestConnectionsOfOneAppOnASharedExit' -count=100 ./ | tee -a "$ROOT/go-xray-tests.log"
: "${ANDROID_HOME:?Android SDK missing}"
: "${ANDROID_NDK_HOME:?Android NDK missing}"
version=$(go list -m -f '{{.Version}}' golang.org/x/mobile)
go install "golang.org/x/mobile/cmd/gomobile@$version" "golang.org/x/mobile/cmd/gobind@$version"
export PATH="$(go env GOPATH)/bin:$PATH"
gomobile init
gomobile bind -target=android/arm64 -androidapi 24 -trimpath -ldflags='-s -w -buildid= -checklinkname=0' -o "$WORK/libv2ray.aar" ./
unzip -p "$WORK/libv2ray.aar" classes.jar > "$WORK/libv2ray.jar"
unzip -p "$WORK/libv2ray.aar" jni/arm64-v8a/libgojni.so > "$WORK/libgojni.so"
test -s "$WORK/libv2ray.jar" && test -s "$WORK/libgojni.so"
file "$WORK/libgojni.so" | grep -q 'ARM aarch64'
go version -m "$WORK/libgojni.so" | tee "$ROOT/xray-module-info.txt"
grep -Fq "$CORE" "$ROOT/xray-module-info.txt"
# Check the Contour extension ABI explicitly, not just the Xray version.
javap -classpath "$WORK/libv2ray.jar" libv2ray.CoreController > "$WORK/abi.txt"
for m in addExit removeExit addEntry removeEntry replaceRules closeUidConnections registerProcessFinder probeQuicOutbound startLoop; do
  grep -Fq "$m(" "$WORK/abi.txt" || { echo "Missing ABI method: $m" >&2; exit 1; }
done
install -m 644 "$WORK/libv2ray.jar" "$ROOT/app/libs/libv2ray.jar"
install -m 644 "$WORK/libgojni.so" "$ROOT/app/src/main/jniLibs/arm64-v8a/libgojni.so"
cp "$WORK/libv2ray.aar" "$ROOT/libv2ray.aar"
(cd "$ROOT"; sha256sum libv2ray.aar app/libs/libv2ray.jar app/src/main/jniLibs/arm64-v8a/libgojni.so > xray-sha256.txt)
