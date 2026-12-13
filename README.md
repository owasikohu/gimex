# gimex v0.3.0

Linux の Fcitx5 から、Wine 上で動く公式 Windows 版 Google 日本語入力の Converter を使う実験的なフロントエンドです。対象は x86_64 Linux の X11 環境です。

v0.3 は Fcitx5 専用です。CLI、Wine 管理、アドオン、統合テストを C++17 にまとめ、Windows 側の IPC クライアントと診断ツールには C を使っています。Python は不要です。IBus を使う場合は [v0.2](https://github.com/owasikohu/gimex/tree/v0.2) を参照してください。

Google とは関係のない非公式プロジェクトです。Google 製の実行ファイル、辞書、インストーラは同梱しません。利用者自身で [Google の公式配布元](https://www.google.co.jp/intl/ja/ime/) から入手し、適用される利用規約に従ってください。

## Docker + ブラウザ (noVNC) で試す

ホストに Fcitx5 や Wine を入れずに、コンテナ内のデスクトップをブラウザで開いて入力を試せます。公式インストーラはイメージに含めず、起動時に読み取り専用で渡します。

[公式サイト](https://www.google.co.jp/intl/ja/ime/)で配布されるのは `GoogleJapaneseInputSetup.exe` (オンラインインストーラ) で、Wine では終了することがあります。そのため Google 公式サーバ (dl.google.com) 上の 64 ビット MSI を使います。利用規約は公式サイトで確認してください。

```sh
git clone https://github.com/owasikohu/gimex.git
cd gimex
./run.sh --download   # 公式 MSI (動作確認済み 3.35.6350.0) を取得して起動
# 手元に MSI がある場合: ./run.sh /path/to/GoogleJapaneseInput64-3.35.6350.0.msi
```

ビルドと初回インストールが終わったら、表示される URL (既定は `http://localhost:6080/vnc.html?autoconnect=true&resize=scale`) をブラウザで開きます。テキストエディタが開いた状態で gimex が有効になっているので、`nihongo` → Space → Enter をそのまま試せます。Ctrl+C で終了します。

- MSI をリポジトリ直下に置けば `./run.sh` だけで自動検出します。
- インストール先の Wine prefix は Docker volume `gimex-data` に残るため、2回目以降はインストーラ指定なしで起動できます。最初からやり直す場合は `docker volume rm gimex-data` してください。
- ポートは `PORT=6081 ./run.sh` のように変更できます。VNC にはパスワードがないため、ポートは localhost にのみ公開します。外部に公開しないでください。
- `docker compose` でも起動できます: `GIMEX_INSTALLER=/path/to/GoogleJapaneseInput64-3.35.6350.0.msi docker compose up --build`

素の docker コマンドでは次のとおりです。

```sh
docker build -t gimex-vnc .
docker run --rm --shm-size=1g -p 127.0.0.1:6080:6080 \
  -v gimex-data:/home/gimex/.local/share/gimex \
  -v /path/to/GoogleJapaneseInput64-3.35.6350.0.msi:/installer/installer.msi:ro \
  gimex-vnc
```

## deb で導入する

1. X11 デスクトップで Fcitx5 が利用できるようにし、**Wine 11 以降の新 WoW64** と公式 Windows 版インストーラを用意します。Wine はパッケージと別に用意してください。確認した組み合わせは Wine 11.0 と 64 ビット MSI 3.35.6350.0 です。配布用 EXE は Wine で終了することがあるため、64 ビット MSI を推奨します。
2. deb があるディレクトリで次を実行します。初回の `gimex setup` はインストーラのパスを尋ねます。Wine の初期化とインストールは一般ユーザーで行います。

```sh
sudo apt install ./gimex_0.3.0_amd64.deb
gimex setup
```

3. Fcitx5 を再起動し、`fcitx5-configtool` の入力メソッドグループに **Google 日本語入力 (gimex)** を追加します。表示されないときは「現在の言語のみ」を解除してください。初めて Fcitx5 を使う場合は [Fcitx5 のセットアップ](https://www.fcitx-im.org/wiki/Setup_Fcitx_5) も確認してください。
4. 入力欄で gimex を選び、`nihongo` → Space → 「日本語」を選択 → Enter を試します。候補の順番は学習履歴で変わります。

既に v0.2 の Fcitx5 アドオンをユーザー領域にインストールしている場合、同名の古いアドオンが優先されることがあります。以前の `FCITX_ADDON_DIRS` と `GIMEX_LAUNCHER` の設定を確認し、同じインストール先で更新するか、旧版を検索対象から外してください。

### セットアップと事前起動

```sh
gimex setup --installer "/path/to/GoogleJapaneseInput64-3.35.6350.0.msi"
gimex convert nihongo
gimex warmup
```

`setup` は専用の Wine prefix を初期化して Windows 10 を設定します。既に Broker があれば再インストールを省略し、変換セッションの作成を確認します。実際の変換は `convert` で確認できます。インストール時の Wine 版、ファイル名、SHA-256、終了コードと MSI の詳細ログは prefix 内の `gimex-install-*` に保存します。

`warmup` は必要に応じて公式 Broker 経由で Converter を起動し、接続確認後に終了します。初回の入力待ちを減らすため、deb 版では以下でログイン時の事前起動を有効にできます。

```sh
install -Dm644 /usr/share/gimex/gimex-warmup.desktop \
    "${XDG_CONFIG_HOME:-$HOME/.config}/autostart/gimex-warmup.desktop"
```

無効にする場合は同じデスクトップの自動起動設定から gimex の項目をオフにします。Converter の存続時間は公式版の動作に依存します。終了後は次のセッション開始時に再接続します。

| 設定 | 用途 |
| --- | --- |
| `GIMEX_PREFIX` | 専用 Wine prefix。既定は `${XDG_DATA_HOME:-$HOME/.local/share}/gimex/wine` |
| `--prefix DIR` | CLI で上記を上書き。通常の `~/.wine` は指定できません |
| `GIMEX_WINE` | Wine 実行ファイル。既定は `wine` |
| `GIMEX_LAUNCHER` | アドオンが起動する CLI のパスを変更するときに使用 |

設定を変更する場合は Fcitx5 と自動起動アプリにも同じ環境変数が渡るようにしてください。

## 入力操作

| 操作 | キー |
| --- | --- |
| ひらがな入力・変換 | `nihongo` → 「にほんご」 → Space |
| 横並びの予測候補を選択 | Tab |
| 縦並びの変換候補を移動 | Space、上下、Page Up/Down |
| 表示中の候補を選択 | 選択中のページで 1〜9、またはクリック |
| 文節の移動・長さの調整 | 左右、Shift＋左右 |
| ひらがな・全角カタカナ | F6・F7 |
| 確定 | Enter |
| 変換を戻す・入力を取り消す | Escape、もう一度 Escape |
| 直接入力との切替 | 半角／全角 |

表示方向や装飾は Fcitx5 のテーマとアプリに依存します。予測段階の数字は通常入力です。Ctrl、Alt、Super のショートカットと、パスワード・機密欄として通知された入力はアプリに渡します。

入力欄ごとにセッションを保持します。起動・変換の応答を非同期で受け取り、最大128件の入力を順番に処理します。起動表示は150ミリ秒待ってから出します。初期接続の上限は15秒、個々の変換応答は3秒です。通信失敗時は待機中の通常キーをアプリに渡し、次の入力で再接続します。既に変換中だった文字列は復元できません。フォーカスを離れると未確定の入力と残りの操作を破棄します。

## ソースからビルド

Debian 系 x86_64 向けの例です。CMake 3.20 以降、C++17、Fcitx5 開発ファイル、MinGW-w64 を使用します。

```sh
sudo apt install cmake g++ make gcc-mingw-w64-x86-64 dpkg-dev \
  fcitx5 fcitx5-config-qt fcitx5-frontend-gtk3 fcitx5-frontend-gtk4 \
  libfcitx5core-dev libfcitx5config-dev libfcitx5utils-dev fonts-noto-cjk
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr
cmake --build build -j2
ctest --test-dir build --output-on-failure
(cd build && cpack -G DEB)
sudo apt install ./build/gimex_0.3.0_amd64.deb
```

インストール前に `build/bin/gimex --help` を実行できます。CLI は同じツリーの `libexec/gimex` にある補助プログラムを使います。別の MinGW コンパイラは `-DMINGW_CC=/path/to/compiler` で指定できます。

ユーザー領域のみにインストールする場合は次の設定を使います。

```sh
cmake -S . -B build-local -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_INSTALL_PREFIX="$HOME/.local" -DCMAKE_INSTALL_LIBDIR=lib
cmake --build build-local -j2
cmake --install build-local
export PATH="$HOME/.local/bin:$PATH"
export FCITX_ADDON_DIRS="$HOME/.local/lib/fcitx5:/usr/lib/$(gcc -print-multiarch)/fcitx5"
gimex setup
fcitx5 -rd
```

### 統合テスト

通常の CTest は Wine を模擬して CLI を確認します。実際の入力テストでは、公式版を導入済みのテスト用 prefix を用意してください。候補を確定するため、変換履歴に影響します。

```sh
sudo apt install xvfb xauth dbus-daemon libglib2.0-dev libglib2.0-bin pkg-config
export GIMEX_PREFIX="/path/to/test-prefix"
cmake -S . -B build -DGIMEX_INTEGRATION_TESTS=ON
cmake --build build -j2
ctest --test-dir build --output-on-failure
```

Xvfb と独立した D-Bus セッションでビルド直後のアドオンを読み込み、起動遅延、フォーカス移動、未確定文字、予測・変換パネル、数字選択、F7、パスワード欄、接続失敗からの復旧、変換処理中の応答性を検査します。

## 互換性と調査用コマンド

Linux アプリでは Fcitx5 → `gimex session` → Wine 上の IPC クライアント → 公式 Converter の順に通信します。公式 Broker の `prelaunch_processes` モードで起動し、名前付きパイプ経由で [IPC](https://github.com/google/mozc/blob/master/src/ipc/ipc.proto) と [変換コマンド](https://github.com/google/mozc/blob/master/src/protocol/commands.proto) を送ります。公式版 3.35.6350.0 では40桁の IPC キーを確認しました。ネイティブ Wayland、選択済みテキストの再変換、Linux 用辞書編集画面は未対応または未検証です。

`gimex install --installer FILE --converter-only` は明示的に再インストールし、`nihongo` の変換を試します。`--converter-only` を省略すると Windows TSF 登録を診断します。単独の診断は `gimex diagnose`、同じ環境での Windows アプリ起動は `gimex run -- notepad.exe` です。

WineHQ 11.0 と 12.0-rc1 では [MSI 3.35.6350.0](https://github.com/microsoft/winget-pkgs/blob/master/manifests/g/Google/JapaneseIME/3.35.6350.0/Google.JapaneseIME.installer.yaml) の RegisterTIP64 が input.dll を読み込めず、エラー126で TSF 登録に失敗します。MSI の終了コードが0でも発生します。Windows アプリへの直接入力にはこの制約が残ります。Fcitx5 からの変換には TSF 登録は不要です。
