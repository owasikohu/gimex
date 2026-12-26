# ビルドとテスト

[README](../README.md) · [Linux への導入](desktop.md)

## ソースからビルド

Debian 系 x86_64 向けの例です。CMake 3.20 以降、C++20、Fcitx5 開発ファイル、MinGW-w64 を使用します。自動取得には curl、CA 証明書、awk、sha256sum が必要です。

```sh
sudo apt install cmake g++ make gcc-mingw-w64-x86-64 dpkg-dev curl ca-certificates mawk \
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

## 統合テスト

CI では `main` への push、プルリクエスト、`v*` タグ、手動実行で deb の作成と Docker デモの起動を検証します。Docker ジョブでは公式 MSI を取得し、Wine で導入後に noVNC の応答、`nihongo` の変換と `cleanup` テストを確認します。ベースイメージのダイジェストは固定していますが、Debian testing の apt パッケージは更新されます。通常の CTest は Wine とダウンロードを模擬して CLI を確認します。実際の入力テストでは、公式版を導入済みのテスト用 prefix を用意してください。候補を確定するため、変換履歴に影響します。

```sh
sudo apt install xvfb xauth dbus-daemon libglib2.0-dev libglib2.0-bin pkg-config
export GIMEX_PREFIX="/path/to/test-prefix"
cmake -S . -B build -DGIMEX_INTEGRATION_TESTS=ON
cmake --build build -j2
ctest --test-dir build --output-on-failure
```

`cleanup` テストでは同じ `gimex session` で入力途中に46秒、F7 変換後に16秒待ち、「ニホンゴ」を一度だけ確定できることを確認します。

Xvfb と独立した D-Bus セッションでビルド直後のアドオンを読み込み、起動遅延、フォーカス移動、未確定文字、予測・変換パネル、数字選択、F7、パスワード欄、リセット時の接続再利用、切断後の再入力と二重確定の防止、変換処理中の応答性を検査します。

## 接続と復旧

Wine 11 と Google 日本語入力 3.35.6350.0 の組み合わせでは、セッションが残っていると約15秒ごとの定期処理で Converter が終了することがあります。v0.3.2 以降は Wine 側のクライアントを残し、確定や取消で未確定文字がなくなった時点で Converter のセッションを解放します。

入力が続いている場合は `session.ipc` の更新時刻から定期処理のタイミングを推定し、直前にセッションを解放します。画面の未確定文字は残し、次のキーを処理する前に未確定の操作だけを再現します。候補を選択中なら一覧も照合します。入力量が多いときや処理の境目では遅延が残ります。境目に重なったキーは最大125ミリ秒の待機に加えて復元処理がかかります。

解放は推定時刻の180ミリ秒前に一度だけ行います。180ミリ秒は負荷による遅れを見込んだ暫定値です。待機中に Converter を維持するための空セッションは、推定時刻の5秒後から30秒おきに作成してすぐ解放します。解放に失敗した場合はセッション ID を保持して終了処理でも解放を試みます。セッション再作成時に `session.ipc` の更新時刻が変わっていれば、古いクライアントを終了し、再接続時に IPC キーと時刻を読み直します。

待機中のセッション解放や接続維持に失敗すると、Wine クライアントは次のキーを待たずに `offline` を通知します。フォーカスのある通常の日本語入力欄では一度だけ再接続を試みます。未確定文字も待機キーもない場合はパネルに通知せず、直接入力中は次の切り替えまで接続を閉じます。

変換応答は最大 1 MiB です。「えもじ」などで候補が千件を超えると、従来の 64 KiB では Windows エラー 234 になることがあります。同じキーの二重処理を避けるため、受信しきれなかった要求をそのまま再送しません。

定期処理の回避策は推定時刻に依存します。時刻がずれた場合、未確定の操作が128件を超えた場合、一部の文節を確定した場合などは、従来の再接続処理が必要になることがあります。

入力欄からフォーカスが外れると、待機中の Wine クライアントを5秒後に終了します。短時間で戻った場合は同じ接続を再利用します。

入力欄ごとに最大128件のキーを順番に処理します。初回接続は応答前に切断された場合に一度だけ再試行し、合計上限は15秒、通常の変換応答は3秒です。起動に150ミリ秒以上かかった場合だけ「日本語入力を起動中…」を表示します。応答待ちがない通常のリセットでは Wine を再起動せず、次の入力前に変換状態を初期化します。

- 名前付きパイプが一時的に見つからない場合（Windows エラー 2）、短い間隔で最大5回再試行します。
- 入力中に接続が切れた場合、同じ入力欄で一度だけ再接続し、未確定の操作を最大128件まで再現します。復旧の上限は5秒です。未確定文字とカーソル位置が一致すれば、未選択の予測候補は更新して入力を続けます。
- 復元できない場合は表示中の未確定文字をそのまま確定し、待機中の文字キーと空白だけをアプリに渡します。先頭が Escape なら未確定文字を取り消します。Backspace や Enter などの特殊キーはアプリに送りません。選択中の候補一覧が再接続前と異なる場合や、一部を確定した直後などもこの扱いです。
- フォーカス移動、入力のリセット、パスワード・機密欄への切替時に復旧用の履歴を破棄します。別の入力欄に復元することはありません。

## 互換性と調査用コマンド

Linux アプリでは Fcitx5 → `gimex session` → Wine 上の IPC クライアント → 公式 Converter の順に通信します。公式 Broker の `prelaunch_processes` モードで起動し、名前付きパイプ経由で [IPC](https://github.com/google/mozc/blob/master/src/ipc/ipc.proto) と [変換コマンド](https://github.com/google/mozc/blob/master/src/protocol/commands.proto) を送ります。公式版 3.35.6350.0 では40桁の IPC キーを確認しました。ネイティブ Wayland、選択済みテキストの再変換、Linux 用辞書編集画面は未対応または未検証です。

`gimex install --installer FILE --converter-only` は明示的に再インストールし、`nihongo` の変換を試します。`--converter-only` を省略すると Windows TSF 登録を診断します。単独の診断は `gimex diagnose`、同じ環境での Windows アプリ起動は `gimex run -- notepad.exe` です。

WineHQ 11.0 と 12.0-rc1 では [MSI 3.35.6350.0](https://github.com/microsoft/winget-pkgs/blob/master/manifests/g/Google/JapaneseIME/3.35.6350.0/Google.JapaneseIME.installer.yaml) の RegisterTIP64 が input.dll を読み込めず、エラー126で TSF 登録に失敗します。MSI の終了コードが0でも発生します。Windows アプリへの直接入力にはこの制約が残ります。Fcitx5 からの変換には TSF 登録は不要です。
