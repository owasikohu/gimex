# gimex

Linux の Fcitx5 から、Wine 上で動く公式 Windows 版 Google 日本語入力の Converter を使う実験的なフロントエンドです。対象は x86_64 Linux の X11 環境です。

IBus を使う場合は [v0.2](https://github.com/owasikohu/gimex/tree/v0.2) を参照してください。

gimex は [BSD 3-Clause](LICENSE) で公開しています。Google とは関係のない非公式プロジェクトです。Google 日本語入力本体・辞書・インストーラは同梱せず、gimex のライセンスの対象外です。[Google の利用規約](https://www.google.co.jp/intl/ja/ime/)を確認してから導入してください。

## インストーラの取得

通常版と Docker 版は初回に同じ処理を実行します。[WinGet の YAML](https://github.com/microsoft/winget-pkgs/blob/master/manifests/g/Google/JapaneseIME/3.35.6350.0/Google.JapaneseIME.installer.yaml) から動作確認済みの **3.35.6350.0 (x64)** の URL と SHA-256 を読み、Google の `dl.google.com` から MSI を取得します。ハッシュが一致した場合のみ導入し、一時ファイルは終了時に削除します。最新版への自動更新は行いません。

手元の公式 MSI を指定するとダウンロードと WinGet 照合を省略します。オンラインインストーラの EXE は Wine 11 で異常終了したため対象外です。

## Docker + ブラウザ (noVNC) で試す

x86_64 の Docker と Compose v2 を使います。ホストへの Wine や Fcitx5 の導入は不要です。

```sh
git clone https://github.com/owasikohu/gimex.git
cd gimex
./run.sh
```

手動なら最後の行を `./run.sh "/path/to/GoogleJapaneseInput64-3.35.6350.0.msi"` に置き換えます。MSI は読み取り専用でマウントします。自動導入は `docker compose up --build` でも実行できます。

ターミナルに「準備完了」と表示されたら [noVNC](http://localhost:6080/vnc.html?autoconnect=true&resize=scale) を開き、エディタで `nihongo` → Space → Enter を試します。Ctrl+C で終了し、次回は `./run.sh` で Docker ボリューム `gimex-data` の導入済み環境を再利用します。

ポートは `PORT=6081 ./run.sh` で変更できます。VNC はパスワードなしのため localhost 以外には公開しないでください。

## deb で導入する

1. X11 デスクトップで Fcitx5 と **Wine 11 以降の新 WoW64** を用意します。
2. [GitHub Actions の CI](https://github.com/owasikohu/gimex/actions/workflows/ci.yml) で `main` の成功した実行を開き、Artifacts から `gimex-amd64` をダウンロードします。ZIP を展開したディレクトリで次を実行します。`gimex setup` は一般ユーザーで実行してください。

```sh
sudo apt install ./gimex_*_amd64.deb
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

### 接続と復旧

Wine 11 と Google 日本語入力 3.35.6350.0 の組み合わせでは、セッションが残っていると約15秒ごとの定期処理で Converter が終了することがあります。v0.3.2 では Wine 側のクライアントを残し、確定や取消で未確定文字がなくなった時点で Converter のセッションを解放します。

入力が続いている場合は `session.ipc` の更新時刻から定期処理のタイミングを推定し、直前にセッションを解放します。画面の未確定文字は残し、次のキーを処理する前に未確定の操作だけを再現します。候補を選択中なら一覧も照合します。入力量が多いときや処理の境目では遅延が残ります。境目に重なったキーは最大125ミリ秒の待機に加えて復元処理がかかります。

この回避策は推定時刻に依存します。時刻がずれた場合、未確定の操作が128件を超えた場合、一部の文節を確定した場合などは、従来の再接続処理が必要になることがあります。

入力欄ごとに最大128件のキーを順番に処理します。初回接続の上限は15秒、通常の変換応答は3秒です。起動に150ミリ秒以上かかった場合だけ「日本語入力を起動中…」を表示します。応答待ちがない通常のリセットでは Wine を再起動せず、次の入力前に変換状態を初期化します。

- 名前付きパイプが一時的に見つからない場合（Windows エラー 2）、短い間隔で最大5回再試行します。
- 入力中に接続が切れた場合、同じ入力欄で一度だけ再接続し、未確定の操作を最大128件まで再現します。復旧の上限は5秒です。未確定文字とカーソル位置が一致すれば、未選択の予測候補は更新して入力を続けます。
- 復元できない場合は表示中の未確定文字をそのまま確定し、待機中の通常キーをアプリに渡します。選択中の候補一覧が再接続前と異なる場合や、一部を確定した直後などもこの扱いです。
- フォーカス移動、入力のリセット、パスワード・機密欄への切替時に復旧用の履歴を破棄します。別の入力欄に復元することはありません。

## ソースからビルド

Debian 系 x86_64 向けの例です。CMake 3.20 以降、C++20、Fcitx5 開発ファイル、MinGW-w64 を使用します。自動取得には curl、CA 証明書、awk、sha256sum が必要です。

```sh
sudo apt install cmake g++ make gcc-mingw-w64-x86-64 dpkg-dev \
  fcitx5 fcitx5-config-qt fcitx5-frontend-gtk3 fcitx5-frontend-gtk4 \
  libfcitx5core-dev libfcitx5config-dev libfcitx5utils-dev fonts-noto-cjk
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr
cmake --build build -j2
ctest --test-dir build --output-on-failure
(cd build && cpack -G DEB)
sudo apt install ./build/gimex_*_amd64.deb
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

CI では `main` への push、プルリクエスト、`v*` タグ、手動実行で deb の作成と Docker イメージのビルドを検証します。通常の CTest は Wine とダウンロードを模擬して CLI を確認します。実際の入力テストでは、公式版を導入済みのテスト用 prefix を用意してください。候補を確定するため、変換履歴に影響します。

```sh
sudo apt install xvfb xauth dbus-daemon libglib2.0-dev libglib2.0-bin pkg-config
export GIMEX_PREFIX="/path/to/test-prefix"
cmake -S . -B build -DGIMEX_INTEGRATION_TESTS=ON
cmake --build build -j2
ctest --test-dir build --output-on-failure
```

`cleanup` テストでは同じ `gimex session` で入力途中と F7 変換後に各16秒待ち、「ニホンゴ」を一度だけ確定できることを確認します。

Xvfb と独立した D-Bus セッションでビルド直後のアドオンを読み込み、起動遅延、フォーカス移動、未確定文字、予測・変換パネル、数字選択、F7、パスワード欄、リセット時の接続再利用、切断後の再入力と二重確定の防止、変換処理中の応答性を検査します。

## 互換性と調査用コマンド

Linux アプリでは Fcitx5 → `gimex session` → Wine 上の IPC クライアント → 公式 Converter の順に通信します。公式 Broker の `prelaunch_processes` モードで起動し、名前付きパイプ経由で [IPC](https://github.com/google/mozc/blob/master/src/ipc/ipc.proto) と [変換コマンド](https://github.com/google/mozc/blob/master/src/protocol/commands.proto) を送ります。公式版 3.35.6350.0 では40桁の IPC キーを確認しました。ネイティブ Wayland、選択済みテキストの再変換、Linux 用辞書編集画面は未対応または未検証です。

`gimex install --installer FILE --converter-only` は明示的に再インストールし、`nihongo` の変換を試します。`--converter-only` を省略すると Windows TSF 登録を診断します。単独の診断は `gimex diagnose`、同じ環境での Windows アプリ起動は `gimex run -- notepad.exe` です。

WineHQ 11.0 と 12.0-rc1 では [MSI 3.35.6350.0](https://github.com/microsoft/winget-pkgs/blob/master/manifests/g/Google/JapaneseIME/3.35.6350.0/Google.JapaneseIME.installer.yaml) の RegisterTIP64 が input.dll を読み込めず、エラー126で TSF 登録に失敗します。MSI の終了コードが0でも発生します。Windows アプリへの直接入力にはこの制約が残ります。Fcitx5 からの変換には TSF 登録は不要です。
