#!/bin/sh
# gimex を Docker + noVNC で一発起動する。
#
#   ./run.sh --download   # 初回: 公式 MSI を Google のサーバから取得して起動
#   ./run.sh /path/to/GoogleJapaneseInput64-*.msi  # 初回 (手元の公式 MSI を指定)
#   ./run.sh              # 2回目以降 / カレントの *.msi を自動検出
#
# 公式サイトで配布されるのは GoogleJapaneseInputSetup.exe (オンライン
# インストーラ) で、Wine では終了することがある。ここでは Google 公式
# サーバ (dl.google.com) 上の 64 ビット MSI を使う。--download は
# 動作確認済みバージョンを SHA-256 検証付きで取得する。利用規約は
# https://www.google.co.jp/intl/ja/ime/ で確認すること。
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
if [ "$installer" = "--download" ]; then
    # 動作確認済みバージョン (winget マニフェスト Google.JapaneseIME
    # 3.35.6350.0 と同じ URL / SHA-256)
    msi=GoogleJapaneseInput64-3.35.6350.0.msi
    if [ ! -f "$msi" ]; then
        echo "公式 MSI を dl.google.com から取得します: $msi"
        curl -fL -o "$msi.tmp" \
            "https://dl.google.com/release2/misc/njkgqollpaugzbfmdwdhbz7vqu_3.35.6350.0/$msi"
        sha=7ccfa2691dd57c3b63c76815f3a95b9706ab3acad574c0124faf198e4cab619d
        if command -v sha256sum >/dev/null 2>&1; then
            echo "$sha  $msi.tmp" | sha256sum -c -
        else
            echo "$sha  $msi.tmp" | shasum -a 256 -c -
        fi
        mv "$msi.tmp" "$msi"
    fi
    installer="./$msi"
fi
if [ -z "$installer" ]; then
    # カレントディレクトリの公式インストーラを自動検出 (64 ビット MSI 優先)
    for f in ./GoogleJapaneseInput64*.msi ./*64*.msi ./*.msi ./*.exe; do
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
公式 Google 日本語入力の MSI が必要です。
公式サイトの配布物は GoogleJapaneseInputSetup.exe ですが、Wine では
終了することがあるため 64 ビット MSI を使います。次のどれかで起動してください:

  ./run.sh --download    (dl.google.com から公式 MSI を取得)
  ./run.sh /path/to/GoogleJapaneseInput64-*.msi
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
