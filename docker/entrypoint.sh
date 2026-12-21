#!/bin/bash
set -euo pipefail

mkdir -p "$XDG_RUNTIME_DIR" "$HOME/.local/share/gimex"
chmod 700 "$XDG_RUNTIME_DIR"
exec 9>"$HOME/.local/share/gimex/demo.lock"
flock -n 9 || { echo "同じボリュームでデモが稼働中です。先に停止してください" >&2; exit 1; }
ready="$XDG_RUNTIME_DIR/ready"
shutdown() {
    rm -f "$ready"
    if [[ -n ${ime:-} ]]; then
        timeout 2 fcitx5-remote -e || kill "$ime" 2>/dev/null || true
        wait "$ime" || true
    fi
    export WINEPREFIX="${GIMEX_PREFIX:-$HOME/.local/share/gimex/wine}"
    wineserver -k || true
    timeout 5 wineserver -w || true
}
trap shutdown EXIT
trap 'exit 0' TERM INT

Xvfb "$DISPLAY" -screen 0 1280x800x24 -nolisten tcp &
xserver=$!
for _ in $(seq 1 50); do
    [ -S "/tmp/.X11-unix/X${DISPLAY#:}" ] && break
    sleep 0.2
done

eval "$(dbus-launch --sh-syntax)"
openbox &
wm=$!
x11vnc -display "$DISPLAY" -listen 127.0.0.1 -rfbport 5900 \
    -forever -shared -nopw -noxdamage -quiet &
vnc=$!
websockify --web=/usr/share/novnc 6080 127.0.0.1:5900 &
web=$!

if [ -e /installer/google.msi ]; then
    [ -f /installer/google.msi ] && [ -r /installer/google.msi ] || { echo "MSI を読み込めません" >&2; exit 1; }
    set -- "$@" --installer /installer/google.msi
fi
gimex setup "$@" &
wait "$!"

fcitx5 --disable=wayland,waylandim &
ime=$!
mousepad "$HOME/welcome.txt" &
editor=$!
services=("$xserver" "$wm" "$vnc" "$web" "$ime" "$editor")
for _ in $(seq 1 50); do
    for pid in "${services[@]}"; do kill -0 "$pid" || exit 1; done
    if timeout 2 fcitx5-remote -s gimex && timeout 2 fcitx5-remote -o &&
       [[ $(timeout 2 fcitx5-remote -n) == gimex ]] &&
       curl -fsS --max-time 2 http://127.0.0.1:6080/vnc.html -o /dev/null &&
       read -rt 2 banner </dev/tcp/127.0.0.1/5900 && [[ $banner == RFB* ]]; then
        touch "$ready"
        echo "準備完了。エディタで nihongo → Space → Enter を試してください。"
        echo "noVNC: http://localhost:${GIMEX_PORT:-6080}/vnc.html?autoconnect=true&resize=scale"
        wait -n "${services[@]}" || true
        echo "デモのプロセスが終了しました" >&2
        exit 1
    fi
    sleep 0.2
done
echo "Fcitx5、VNC または noVNC に接続できません" >&2
exit 1
