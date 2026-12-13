#!/bin/sh
# gimex を Docker + noVNC で一発起動する。
#
#   ./run.sh /path/to/GoogleJapaneseInput64.msi   # 初回 (公式インストーラを指定)
#   ./run.sh                                      # 2回目以降 / カレントの *.msi を自動検出
#
# 公式インストーラはイメージに含めず、読み取り専用で bind mount する。
# インストール先の Wine prefix は volume "gimex-data" に残るので、
# 2回目以降はインストーラなしで起動できる。作り直す場合は
#   docker volume rm gimex-data
set -eu
cd "$(dirname "$0")"
port="${PORT:-6080}"
url="http://localhost:$port/vnc.html?autoconnect=true&resize=scale"

if docker ps --format '{{.Names}}' | grep -qx gimex-vnc; then
    echo "既に起動しています: $url"
    exit 0
fi

installer="${1:-}"
if [ -z "$installer" ]; then
    # カレントディレクトリの公式インストーラを自動検出 (64 ビット MSI 優先)
    for f in ./GoogleJapaneseInput64.msi ./*64*.msi ./*.msi ./*.exe; do
        if [ -f "$f" ]; then installer="$f"; break; fi
    done
fi

set --
if [ -n "$installer" ]; then
    if [ ! -f "$installer" ]; then
        echo "インストーラが見つかりません: $installer" >&2
        exit 1
    fi
    case "$installer" in
        *.msi|*.MSI) ext=msi ;;
        *.exe|*.EXE) ext=exe ;;
        *) echo "公式 MSI または EXE を指定してください: $installer" >&2; exit 1 ;;
    esac
    abs=$(CDPATH= cd -- "$(dirname -- "$installer")" && pwd)/$(basename -- "$installer")
    set -- -v "$abs:/installer/installer.$ext:ro"
elif ! docker volume inspect gimex-data >/dev/null 2>&1; then
    cat >&2 <<'EOF'
公式 Google 日本語入力のインストーラが必要です。
https://www.google.co.jp/intl/ja/ime/ から 64 ビット MSI を入手して、
次のどちらかで起動してください:

  ./run.sh /path/to/GoogleJapaneseInput64.msi
  (または MSI をこのディレクトリに置いて ./run.sh)
EOF
    exit 1
fi

docker build -t gimex-vnc .
echo
echo "ブラウザで開いてください: $url"
echo "(初回はインストールに数分かかります。進捗はこの画面と VNC 画面に出ます。Ctrl+C で終了)"
echo
exec docker run --rm --name gimex-vnc --shm-size=1g \
    -p "127.0.0.1:$port:6080" \
    -v gimex-data:/home/gimex/.local/share/gimex \
    "$@" \
    gimex-vnc
