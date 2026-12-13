#!/bin/bash
set -euo pipefail

mkdir -p "$XDG_RUNTIME_DIR" "$HOME/.local/share/gimex"
chmod 700 "$XDG_RUNTIME_DIR"

Xvfb "$DISPLAY" -screen 0 1280x800x24 -nolisten tcp &
for _ in $(seq 1 50); do
    [ -S "/tmp/.X11-unix/X${DISPLAY#:}" ] && break
    sleep 0.2
done

eval "$(dbus-launch --sh-syntax)"
openbox &
x11vnc -display "$DISPLAY" -listen 127.0.0.1 -rfbport 5900 \
    -forever -shared -nopw -noxdamage -quiet -bg
websockify --web=/usr/share/novnc 6080 127.0.0.1:5900 &

echo "noVNC: http://localhost:6080/vnc.html?autoconnect=true&resize=scale"

if [ -f /installer/google.msi ]; then
    set -- --installer /installer/google.msi
fi
gimex setup "$@"

fcitx5 -d --disable=wayland,waylandim
for _ in $(seq 1 50); do
    fcitx5-remote -s gimex && break
    sleep 0.2
done
fcitx5-remote -o
mousepad "$HOME/welcome.txt" &

echo "準備完了。エディタで nihongo → Space → Enter を試してください。"
trap 'exit 0' TERM INT
wait
