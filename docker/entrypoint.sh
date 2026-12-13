#!/bin/bash
# Xvfb + openbox + x11vnc + noVNC を起動し、公式インストーラが
# 渡されていれば初回だけ gimex setup を実行してから Fcitx5 と
# テキストエディタを開く。
set -u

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

# インストーラの場所: 環境変数 > /installer 配下 > /installer.msi|exe
installer="${GIMEX_INSTALLER:-}"
if [ -z "$installer" ] || [ ! -f "$installer" ]; then
    installer=""
    for f in /installer/*.msi /installer/*.exe /installer.msi /installer.exe; do
        if [ -f "$f" ]; then installer="$f"; break; fi
    done
fi

prefix="${GIMEX_PREFIX:-$HOME/.local/share/gimex/wine}"
broker=""
for d in "Program Files (x86)" "Program Files"; do
    p="$prefix/drive_c/$d/Google/Google Japanese Input/GoogleIMEJaBroker.exe"
    [ -f "$p" ] && broker="$p"
done

setup_log=/tmp/gimex-setup.log
: >"$setup_log"
# セットアップの進捗を VNC 画面でも見えるようにする
xterm -geometry 100x30+40+40 -title "gimex setup" \
    -e tail -n +1 -f "$setup_log" &
status_term=$!

if [ -n "$broker" ]; then
    echo "Google 日本語入力は導入済みです。接続確認をします。" | tee -a "$setup_log"
    gimex setup 2>&1 | tee -a "$setup_log" || true
elif [ -n "$installer" ]; then
    echo "公式インストーラ $installer をインストールします (初回は数分かかります)。" \
        | tee -a "$setup_log"
    gimex setup --installer "$installer" 2>&1 | tee -a "$setup_log"
    if [ "${PIPESTATUS[0]}" -ne 0 ]; then
        echo "セットアップに失敗しました。上のログを確認してください。" | tee -a "$setup_log"
    fi
else
    {
        echo "公式 Google 日本語入力のインストーラが渡されていません。"
        echo "https://www.google.co.jp/intl/ja/ime/ から 64 ビット MSI を入手し、"
        echo "次のように起動し直してください:"
        echo "  ./run.sh /path/to/GoogleJapaneseInput64.msi"
    } | tee -a "$setup_log"
fi

kill "$status_term" 2>/dev/null || true

fcitx5 -d
sleep 1
mousepad "$HOME/welcome.txt" &

echo "準備完了。ブラウザで http://localhost:6080/vnc.html?autoconnect=true&resize=scale を開いてください。"
trap 'WINEPREFIX="$prefix" wineserver -k 2>/dev/null; kill $(jobs -p) 2>/dev/null; exit 0' TERM INT
wait
