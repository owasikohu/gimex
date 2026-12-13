#!/bin/sh
set -eu
cli=$1
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
export GIMEX_WINE="$work/Wine mock"
export GIMEX_PREFIX="$work/ime prefix"
export GIMEX_TEST_LOG="$work/actions"
cat > "$GIMEX_WINE" <<'MOCK'
#!/bin/sh
set -eu
printf '%s\n' "$*" >> "$GIMEX_TEST_LOG"
test "$XMODIFIERS" = '@im=none'
test -z "${WAYLAND_DISPLAY:-}"
test "$WINEPREFIX" = "$GIMEX_PREFIX"
case "$1" in
    --version) echo wine-11 ;;
    wineboot) touch "$WINEPREFIX/system.reg" ;;
    winecfg) test "$3" = win10 ;;
    winepath) printf '%s\r\n' "$3" ;;
    msiexec)
        test -f "$3" && test "$4" = /qn
        dir="$WINEPREFIX/drive_c/Program Files/Google/Google Japanese Input"
        mkdir -p "$dir"
        touch "$dir/GoogleIMEJaBroker.exe"
        ;;
    *GoogleIMEJaBroker.exe) touch "$WINEPREFIX/started" ;;
    *gimex-converter.exe)
        test -e "$WINEPREFIX/started" || exit 2
        if [ "$2" = --session ]; then
            echo ready
        else
            test "$2" = nihongo
            echo 日本語
        fi
        ;;
    *gimex-probe.exe) exit 9 ;;
    program) test "$2" = 'a b' ;;
    *) exit 1 ;;
esac
MOCK
chmod +x "$GIMEX_WINE"
expect_failure() {
    if "$@" >"$work/error" 2>&1; then
        echo "unexpected success: $*" >&2
        exit 1
    fi
}
test "$("$cli" --version)" = "gimex 0.3.0"
expect_failure "$cli" ibus
expect_failure "$cli" setup --prefix "$HOME/.wine" --installer bogus
expect_failure "$cli" convert 123
expect_failure "$cli" session
expect_failure "$cli" setup </dev/null
test ! -e "$GIMEX_TEST_LOG"
touch "$work/日本語 入力.MSI"
"$cli" setup --installer "$work/日本語 入力.MSI"
"$cli" setup --installer "$work/日本語 入力.MSI"
test "$(grep -c '^msiexec ' "$GIMEX_TEST_LOG")" = 1
test "$(grep -c 'prelaunch_processes' "$GIMEX_TEST_LOG")" = 1
test "$("$cli" session)" = ready
test "$("$cli" convert --prefix "$GIMEX_PREFIX" nihongo)" = 日本語
"$cli" run -- program 'a b'
"$cli" diagnose && exit 1 || test "$?" -eq 9
