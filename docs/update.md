# v0.3.4 への更新

[README](../README.md) · [Docker](docker.md) · [デスクトップ](desktop.md)

v0.3.4 では初回接続の再試行、待機中の切断通知、大量の候補がある「えもじ」の変換、直接入力への切り替えを改善しました。Fcitx5 アドオンと Wine 側のクライアントを一緒に更新してください。

**v0.3 系を使っている場合、Google 日本語入力の再インストールは不要です。** 入力中の文字を確定し、今と同じ方法で gimex を更新します。既存の Wine prefix と Fcitx5 の設定をそのまま使います。Google 日本語入力本体のバージョンは変わりません。

| 今の導入方法 | 更新手順 |
| --- | --- |
| ブラウザで試している、旧 `./run.sh` を使っている | [Docker Compose](#docker-compose) |
| `dpkg-query -W gimex` でバージョンが出る | [deb パッケージ](#deb-パッケージ) |
| 自分で `cmake --install` を実行した | [ソースからの更新](#ソースからの更新) |

## Docker Compose

デモ内のエディタで保存した文書はコンテナの作り直しで消えます。必要な文章を先に取り出してください。旧 `./run.sh` を含め、前面で実行中なら Ctrl+C で終了します。以前のリポジトリのディレクトリで実行します。

```sh
docker compose stop
git switch main
git pull --ff-only
docker compose up --build -d --wait
docker compose exec gimex gimex --version
docker compose exec gimex gimex convert nihongo
```

`main` の最新版に更新します。[noVNC](http://localhost:6080/vnc.html?autoconnect=true&resize=scale) を開き直してください。ポートを変えていた場合は以前と同じ `PORT` を指定します。次回からは `docker compose up` だけで起動できます。

公式 MSI を手動指定していた場合も、導入済みなら再指定は不要です。**`docker compose down -v` は変換履歴を含む `gimex-data` を削除するので、更新には使わないでください。**

## deb パッケージ

GitHub にログインし、[v0.3.4 の CI](https://github.com/owasikohu/gimex/actions/workflows/ci.yml?query=branch%3Av0.3.4) の成功した実行から **Artifacts → gimex-amd64** をダウンロードします。ZIP を展開したディレクトリで実行します。

```sh
sudo apt install ./gimex_0.3.4_amd64.deb
fcitx5 -rd
gimex --version
gimex convert nihongo
```

事前のアンインストールは不要です。ログイン時の warmup 設定も引き継がれます。CI の成果物が期限切れの場合は [ビルド手順](development.md#ソースからビルド) に沿って同じタグから deb を作れます。

## ソースからの更新

以前と同じ作業ディレクトリ、ビルドディレクトリ、インストール先を使います。次はユーザー領域に導入した場合の例です。

```sh
git switch main
git pull --ff-only
cmake -S . -B build-local -DCMAKE_BUILD_TYPE=Release \\
  -DCMAKE_INSTALL_PREFIX="$HOME/.local" -DCMAKE_INSTALL_LIBDIR=lib
cmake --build build-local -j2
ctest --test-dir build-local --output-on-failure
cmake --install build-local
fcitx5 -rd
gimex --version
gimex convert nihongo
```

システム領域に直接導入した場合は以前のビルドディレクトリと設定を使い、インストールの行だけ `sudo cmake --install build` のように実行します。ソースから deb を作って導入した場合は、新しい deb を作って上の apt 手順で更新します。

## バージョンの確認とトラブル対応

- **特定の版に固定したい**　上の Git 手順の `git switch main` と `git pull --ff-only` を `git fetch origin tag v0.3.4` と `git switch --detach v0.3.4` に置き換えます。通常の更新に戻すときは `git switch main` から再開します。
- **成功の目安**　`gimex --version` が `gimex 0.3.4`（main はそれ以降の場合あり）を表示し、エディタで `nihongo` → Space → Enter が使えます。学習履歴によって第一候補は変わります。
- **古い版が表示される**　`type -a gimex` と `GIMEX_LAUNCHER`、`FCITX_ADDON_DIRS` を確認してください。ユーザー領域とシステム領域の両方に導入していると、古い CLI やアドオンが優先される場合があります。
- **変換できない**　以前と同じユーザー、`GIMEX_PREFIX`、`XDG_DATA_HOME` を使っているか確認します。新しい場所に初期化する前に、元の prefix を確認してください。デスクトップでは `wine --version` と `gimex setup` で診断できます。Docker は [ログと修復手順](docker.md#導入に失敗した場合の修復) を参照してください。
- **v0.2 以前**　IBus 版からの自動移行はありません。[Fcitx5 の導入手順](desktop.md) に沿って設定し、旧アドオンとの重複に注意してください。
