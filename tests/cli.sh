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
        touch "$dir/GoogleIMEJaBroker.exe" "$dir/GoogleIMEJaConverter.exe"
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
export PATH="$work:$PATH"
cat > "$work/curl" <<'MOCK'
#!/bin/sh
set -eu
echo fetch >> "$GIMEX_TEST_LOG"
for url do :; done
case "$url" in
    *.yaml)
        cat <<YAML
PackageIdentifier: Google.JapaneseIME
PackageVersion: 3.35.6350.0
InstallerType: wix
Installers:
- Architecture: x86
  InstallerUrl: https://example.org/x86.msi
- Architecture: x64
  InstallerUrl: https://${HOST_TEST:-dl.google.com}/release2/misc/test/GoogleJapaneseInput64-3.35.6350.0.msi
  InstallerSha256: $(printf test | sha256sum | cut -c1-64)
YAML
        ;;
    *.msi) printf '%s' "${MSI_TEST:-test}" ;;
    *) exit 1 ;;
esac
MOCK
chmod +x "$work/curl"
expect_failure() {
    if "$@" >"$work/error" 2>&1; then
        echo "unexpected success: $*" >&2
        exit 1
    fi
}
test "$("$cli" --version)" = "gimex $2"
expect_failure "$cli" ibus
expect_failure "$cli" setup --prefix "$HOME/.wine" --installer bogus
expect_failure "$cli" convert 123
expect_failure "$cli" session
touch "$work/setup.exe"
expect_failure "$cli" setup --installer "$work/setup.exe"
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
"$cli" setup
test "$(grep -c '^fetch' "$GIMEX_TEST_LOG")" = 0
export GIMEX_PREFIX="$work/auto"
HOST_TEST=example.org expect_failure "$cli" setup
test "$(grep -c '^fetch' "$GIMEX_TEST_LOG")" = 1
MSI_TEST=corrupt expect_failure "$cli" setup
test ! -e "$GIMEX_PREFIX"
"$cli" setup
"$cli" setup
test "$(grep -c '^fetch' "$GIMEX_TEST_LOG")" = 5
test "$(grep -c '^msiexec ' "$GIMEX_TEST_LOG")" = 2
dir="$GIMEX_PREFIX/drive_c/Program Files/Google/Google Japanese Input"
rm "$dir/GoogleIMEJaConverter.exe"
"$cli" setup --installer "$work/日本語 入力.MSI"
test -f "$dir/GoogleIMEJaConverter.exe"
"$cli" setup --repair
test "$(grep -c '^fetch' "$GIMEX_TEST_LOG")" = 7
test "$(grep -c '^msiexec .*REINSTALLMODE=amus' "$GIMEX_TEST_LOG")" = 4
