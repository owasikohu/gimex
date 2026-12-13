#!/bin/sh
set -eu
: "${GIMEX_PREFIX:?Set GIMEX_PREFIX to a working Wine prefix}"
cd "$(dirname "$0")/.."
export IBUS_ADDRESS=unix:abstract=gimex-test-$$
ibus-daemon -ds --address="$IBUS_ADDRESS"
/usr/bin/python3 ./gimex ibus --prefix "$GIMEX_PREFIX" &
engine=$!
trap 'kill "$engine" 2>/dev/null || true; ibus exit || true' EXIT
/usr/bin/python3 tests/ibus_flow.py
