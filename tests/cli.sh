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
    --version) echo "${WINE_TEST:-wine-11.0 (Debian)}" ;;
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
# Let the real checksum tool verify the fixture bytes in place of the 47 MB MSI.
export PIN=7ccfa2691dd57c3b63c76815f3a95b9706ab3acad574c0124faf198e4cab619d
export REAL_SHA=$(command -v sha256sum)
cat > "$work/sha256sum" <<'MOCK'
#!/bin/sh
set -eu
if [ "${1:-}" = -c ]; then
    read -r hash name
    test "$hash" = "$PIN"
    printf 'test' | "$REAL_SHA" | sed "s/  -$/  $name/" | "$REAL_SHA" -c -
else
    exec "$REAL_SHA" "$@"
fi
MOCK
cat > "$work/wineserver" <<'MOCK'
#!/bin/sh
test "$1" = -w && test -z "${SERVER_BUSY:-}"
MOCK
chmod +x "$work/sha256sum" "$work/wineserver"
export WINESERVER="$work/wineserver" PATH="$work:$PATH"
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
  InstallerSha256: ${HASH_TEST:-$PIN}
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
WINE_TEST=wine-10.19 expect_failure "$cli" setup
grep -q 'Wine 11' "$work/error"
WINE_TEST=unknown expect_failure "$cli" setup
if grep -Eq '^(wineboot|fetch)' "$GIMEX_TEST_LOG"; then exit 1; fi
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
test ! -e "$GIMEX_PREFIX/system.reg"
HASH_TEST=$(printf test | sha256sum | cut -c1-64) expect_failure "$cli" setup
grep -q '固定値' "$work/error"
test "$(grep -c '^fetch' "$GIMEX_TEST_LOG")" = 4
"$cli" setup
"$cli" setup
test "$(grep -c '^fetch' "$GIMEX_TEST_LOG")" = 6
test "$(grep -c '^msiexec ' "$GIMEX_TEST_LOG")" = 2
dir="$GIMEX_PREFIX/drive_c/Program Files/Google/Google Japanese Input"
rm "$dir/GoogleIMEJaConverter.exe"
"$cli" setup --installer "$work/日本語 入力.MSI"
test -f "$dir/GoogleIMEJaConverter.exe"
"$cli" setup --repair
test "$(grep -c '^fetch' "$GIMEX_TEST_LOG")" = 8
test "$(grep -c '^msiexec .*REINSTALLMODE=amus' "$GIMEX_TEST_LOG")" = 4
test -z "$(find "$GIMEX_PREFIX" -name google.msi -print)"
SERVER_BUSY=1 expect_failure "$cli" setup --repair
grep -q 'Wine の停止' "$work/error"
(
    flock -s 9
    "$cli" warmup
    expect_failure "$cli" setup --repair
    grep -q '使用中' "$work/error"
    flock -x 9
    expect_failure "$cli" warmup
    expect_failure "$cli" install --installer "$work/日本語 入力.MSI"
) 9<"$GIMEX_PREFIX"
test "$(grep -c '^msiexec ' "$GIMEX_TEST_LOG")" = 4
