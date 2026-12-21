# Linux デスクトップで使う

[README](../README.md) · [Docker で試す](docker.md) · [ソースからビルド](development.md)

対象は x86_64 Linux の X11 環境です。Fcitx5 と **Wine 11 以降の新 WoW64** を用意してください。初めて Fcitx5 を使う場合は [公式セットアップ手順](https://www.fcitx-im.org/wiki/Setup_Fcitx_5) に沿って入力環境を整えます。IBus 用の旧版は [v0.2](https://github.com/owasikohu/gimex/tree/v0.2) にあります。

既に導入済みの方は [更新手順](update.md) を参照してください。

## 1. gimex をインストールする

Debian 系では GitHub にログインし、[CI](https://github.com/owasikohu/gimex/actions/workflows/ci.yml) で `v0.3.3` の成功した実行を開きます。**Artifacts** から `gimex-amd64` をダウンロードして展開し、deb があるディレクトリで実行してください。

```sh
sudo apt install ./gimex_0.3.3_amd64.deb
```

## 2. Google 日本語入力をセットアップする

[配布元と利用規約](../README.md#インストーラとライセンス)を確認してから、普段入力に使うユーザーで実行します。初回は公式 MSI を自動取得します。

```sh
gimex setup
gimex convert nihongo
```

公式 MSI を手元に用意した場合は、最初の行を次のコマンドに置き換えます。

```sh
gimex setup --installer "/path/to/GoogleJapaneseInput64-3.35.6350.0.msi"
```

`setup` は専用の Wine prefix を初期化して Windows 10 を設定します。Broker、Converter と `system.reg` がそろっていれば再インストールを省略し、変換セッションの作成を確認します。ファイルがそろっていても壊れている場合は、入力を終了してから `gimex setup --repair` で同じ prefix に再導入できます。手元の MSI を使う場合は `--installer FILE` も指定します。実際の変換は `convert` で確認できます。インストール時の Wine 版、ファイル名、SHA-256、終了コードと MSI の詳細ログは prefix 内の `gimex-install-*` に保存します。

`setup`、`install`、`warmup` は Wine のメジャーバージョンを確認します。新 WoW64 の有効化は別途必要です。同じ prefix で入力中やインストール中は再導入できません。修復のときは入力を確定し、`fcitx5-remote -e` で Fcitx5 を終了し、専用環境の Wine アプリを閉じます。Converter が残る場合は終了まで1〜2分待ってから再試行します。別の Wine を指定した場合は `WINESERVER` にも対応する実行ファイルを指定してください。修復後は `fcitx5 -rd` で入力を再開します。

## 3. Fcitx5 で有効にする

作業中の入力を確定してから Fcitx5 を再起動し、設定を開きます。

```sh
fcitx5 -rd
fcitx5-configtool
```

入力メソッドグループに **Google 日本語入力 (gimex)** を追加します。見つからないときは「現在の言語のみ」を解除してください。エディタで gimex に切り替え、`nihongo` → Space → Enter を試します。

既に v0.2 の Fcitx5 アドオンをユーザー領域にインストールしている場合、同名の古いアドオンが優先されることがあります。以前の `FCITX_ADDON_DIRS` と `GIMEX_LAUNCHER` の設定を確認し、同じインストール先で更新するか、旧版を検索対象から外してください。

## 初回入力を早くする

`warmup` は必要に応じて公式 Broker 経由で Converter を起動し、接続確認後に終了します。初回の入力待ちを減らすため、deb 版では以下でログイン時の事前起動を有効にできます。

```sh
install -Dm644 /usr/share/gimex/gimex-warmup.desktop \
    "${XDG_CONFIG_HOME:-$HOME/.config}/autostart/gimex-warmup.desktop"
```

無効にする場合は同じデスクトップの自動起動設定から gimex の項目をオフにします。Converter の存続時間は公式版の動作に依存します。終了後は次のセッション開始時に再接続します。

## 環境変数とオプション

| 設定 | 用途 |
| --- | --- |
| `GIMEX_PREFIX` | 専用 Wine prefix。既定は `${XDG_DATA_HOME:-$HOME/.local/share}/gimex/wine` |
| `--prefix DIR` | CLI で上記を上書き。通常の `~/.wine` は指定できません |
| `GIMEX_WINE` | Wine 実行ファイル。既定は `wine` |
| `GIMEX_LAUNCHER` | アドオンが起動する CLI のパスを変更するときに使用 |

設定を変更する場合は Fcitx5 と自動起動アプリにも同じ環境変数が渡るようにしてください。

## 入力できないとき

- `gimex convert nihongo` が失敗する場合は `gimex setup` を再実行し、Wine のバージョン、`DISPLAY`、導入先の prefix を確認します。
- CLI で変換できる場合は `fcitx5-remote -n` で現在の入力メソッドを確認します。対象アプリに合った GTK または Qt の Fcitx5 フロントエンドも必要です。
- 変換中に接続が切れる場合は[復旧の仕組みと制約](development.md#接続と復旧)を参照してください。
