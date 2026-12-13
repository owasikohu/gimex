#!/bin/sh
set -eu
: "${GIMEX_PREFIX:?Set GIMEX_PREFIX to a working Wine prefix}"
cd "$(dirname "$0")/.."
work=$(mktemp -d)
export XDG_CONFIG_HOME="$work/config"
mkdir -p "$XDG_CONFIG_HOME/fcitx5"
cat > "$XDG_CONFIG_HOME/fcitx5/profile" <<'EOF'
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
EOF
export GIMEX_LAUNCHER="$work/slow-start"
export GIMEX_TEST_ROOT="$PWD"
cat > "$GIMEX_LAUNCHER" <<'EOF'
#!/bin/sh
sleep 1
if [ -f "$GIMEX_LAUNCHER.fail" ]; then
    exit 1
fi
exec "$GIMEX_TEST_ROOT/gimex" "$@"
EOF
chmod +x "$GIMEX_LAUNCHER"
fcitx5 --disable=wayland,waylandim >"$work/log" 2>&1 &
daemon=$!
trap 'kill "$daemon" 2>/dev/null || true; wait "$daemon" || true; rm -rf "$work"' EXIT
gdbus wait --session --timeout 10 org.fcitx.Fcitx5
/usr/bin/python3 tests/fcitx5_flow.py || { cat "$work/log"; exit 1; }
