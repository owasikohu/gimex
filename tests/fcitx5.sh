#!/bin/sh
set -eu
: "${GIMEX_PREFIX:?Set GIMEX_PREFIX to a working Wine prefix}"
work=$(mktemp -d)
export XDG_CONFIG_HOME="$work/config" XDG_DATA_HOME="$work/data"
export FCITX_ADDON_DIRS="$work/addon:${FCITX_ADDON_DIRS:-/usr/lib/$(gcc -print-multiarch)/fcitx5}"
mkdir -p "$XDG_CONFIG_HOME/fcitx5" "$XDG_DATA_HOME" "$work/addon"
ln -s "$4" "$XDG_DATA_HOME/fcitx5"
ln -s "$3" "$work/addon/libgimex.so"
cat > "$XDG_CONFIG_HOME/fcitx5/config" <<'CONFIG'
[Hotkey/TriggerKeys]
0=Control+space
CONFIG
cat > "$XDG_CONFIG_HOME/fcitx5/profile" <<'PROFILE'
[Groups/0]
Name=Default
Default Layout=us
DefaultIM=gimex

[Groups/0/Items/0]
Name=keyboard-us

[Groups/0/Items/1]
Name=gimex

[GroupOrder]
0=Default
PROFILE
export GIMEX_LAUNCHER="$work/slow-start" GIMEX_TEST_CLI="$1"
cat > "$GIMEX_LAUNCHER" <<'LAUNCH'
#!/bin/sh
if [ -f "$GIMEX_LAUNCHER.once" ]; then
    mv "$GIMEX_LAUNCHER.once" "$GIMEX_LAUNCHER.retried"
    exit 1
fi
if [ -f "$GIMEX_LAUNCHER.fail" ]; then exit 1; fi
if [ -f "$GIMEX_LAUNCHER.broken" ]; then
    echo ready
    read -r request
    printf 'state 1 1 -1 2\nsegment 1\n.\n'
    exit 0
fi
if [ -f "$GIMEX_LAUNCHER.idle" ]; then
    echo ready
    if [ ! -f "$GIMEX_LAUNCHER.expired" ]; then
        read -r request
        printf 'state 1 0 -1 0\ncommit 63\n.\n'
        for i in $(seq 1 100); do [ ! -f "$GIMEX_LAUNCHER.expired" ] || break; sleep 0.05; done
        printf 'offline\r\n'
        read -r request || exit 0
        exit 1
    fi
    touch "$GIMEX_LAUNCHER.restored"
    read -r request
    test "$request" = "key 1 100 0" || exit 1
    printf 'state 1 0 -1 0\ncommit 64\n.\n'
    while read -r request; do :; done
    touch "$GIMEX_LAUNCHER.closed"
    exit 0
fi
if [ -f "$GIMEX_LAUNCHER.drop" ]; then
    echo ready
    read -r request
    test "$request" = "key 1 97 0" || exit 1
    printf 'state 1 1 -1 2\nsegment 1 e38182\n'
    if [ -f "$GIMEX_LAUNCHER.retry" ]; then echo 'candidate 0 e38182'; fi
    echo .
    read -r request
    if [ ! -f "$GIMEX_LAUNCHER.retry" ]; then
        touch "$GIMEX_LAUNCHER.retry"
        exit 1
    fi
    test "$request" = "key 1 105 0" || exit 1
    printf 'state 1 2 -1 2\nsegment 1 e38182e38184\n.\n'
    read -r request
    test "$request" = "key 3 5 0" || exit 1
    printf 'state 1 0 -1 0\ncommit e38182e38184\n.\n'
    exit 0
fi
if [ -f "$GIMEX_LAUNCHER.delay" ]; then
    echo ready
    read -r request
    sleep 1
    printf 'state 1 0 -1 0\ncommit 78\n.\n'
    exit 0
fi
sleep 1
exec "$GIMEX_TEST_CLI" "$@"
LAUNCH
chmod +x "$GIMEX_LAUNCHER"
export FCITX_X11_USE_CLIENT_SIDE_UI=1
fcitx5 --disable=wayland,waylandim >"$work/log" 2>&1 &
daemon=$!
trap 'kill "$daemon" 2>/dev/null || true; wait "$daemon" || true; rm -rf "$work"' EXIT
gdbus wait --session --timeout 10 org.fcitx.Fcitx5
"$2" || { cat "$work/log"; exit 1; }
