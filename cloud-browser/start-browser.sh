#!/bin/bash
set -euo pipefail

export DISPLAY=:10
export XDG_RUNTIME_DIR="$HOME/session-runtime"
export XAUTHORITY="$XDG_RUNTIME_DIR/Xauthority"
mkdir -p "$XDG_RUNTIME_DIR"
chmod 0700 "$XDG_RUNTIME_DIR"
touch "$XAUTHORITY"
xauth add "$DISPLAY" . "$(od -An -N16 -tx1 /dev/urandom | tr -d ' \n')"

Xvfb "$DISPLAY" -auth "$XAUTHORITY" -screen 0 540x960x24 -nolisten tcp &
for _ in {1..100}; do
    [[ -S /tmp/.X11-unix/X10 ]] && break
    sleep 0.1
done
[[ -S /tmp/.X11-unix/X10 ]] || exit 1
openbox --sm-disable &

# Start Chromium with its normal sandbox, not --no-sandbox. If the host refuses sandboxing,
# fail rather than starting an unsafe session.
chromium --user-data-dir="$HOME/chromium" --window-position=0,0 --window-size=540,960 \
    --start-maximized --disable-background-networking --disable-quic --disable-gpu \
    --no-first-run --no-default-browser-check --disable-features=AsyncDns \
    --host-resolver-rules='MAP * ~NOTFOUND, EXCLUDE 10.77.31.10, EXCLUDE 10.77.32.10' about:blank &
browser_pid=$!
sleep 2
kill -0 "$browser_pid"
x11vnc -display "$DISPLAY" -auth "$XAUTHORITY" -localhost -rfbport 5900 -forever -nevershared -dontdisconnect -nopw -noremote -quiet &
websockify --web /usr/share/novnc 6080 127.0.0.1:5900 &
# Tor/I2P proxy not available or display process exited: no alternate local renderer.
wait -n
exit 1
