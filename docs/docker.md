# Docker Compose で試す

[README](../README.md) · [Linux デスクトップへの導入](desktop.md)

リポジトリ直下で実行します。コンテナは `linux/amd64` 専用です。ARM ホストでは amd64 エミュレーションが必要で、Wine の動作は未検証です。初回は Docker イメージのビルドと [Google 日本語入力の取得](../README.md#インストーラとライセンス) にネット接続が必要です。

## 起動と停止

```sh
docker compose up
```

Converter、Fcitx5 の入力メソッド、VNC、noVNC の接続確認が済むと「準備完了」と表示されます。その後に表示される URL を開きます。既定は [localhost:6080](http://localhost:6080/vnc.html?autoconnect=true&resize=scale) です。noVNC にはパスワードがないため、公開先は `127.0.0.1` のままにしてください。

| 操作 | コマンド |
| --- | --- |
| バックグラウンドで起動し準備完了まで待つ | `docker compose up -d --wait` |
| 起動状態を確認 | `docker compose ps -a` |
| ログを追う | `docker compose logs -f gimex` |
| 停止 | 前面なら Ctrl+C、バックグラウンドなら `docker compose stop` |
| 再起動 | `docker compose restart gimex` |
| コンテナとネットワークを削除 | `docker compose down` |

Wine の導入先と変換履歴はボリューム `gimex-data` に残ります。`docker compose down -v` はこのデータも削除します。エディタの文書はボリュームの対象外です。コンテナの削除や更新で失われるため、試し書きに使ってください。

## 更新

```sh
git pull --ff-only
docker compose up --build
```

以前の `./run.sh` で起動中なら先に Ctrl+C で停止します。既存の `gimex-data` を再利用でき、MSI の再指定は不要です。`./run.sh` と `./run.sh --download` も互換用に残しています。

## ポートを変える

```sh
PORT=6081 docker compose up
```

[localhost:6081](http://localhost:6081/vnc.html?autoconnect=true&resize=scale) を開きます。毎回同じポートで起動する場合は、リポジトリ直下の `.env` に `PORT=6081` と記載します。

## 手元の公式 MSI を使う

初回の自動取得を省きたい場合は、公式 x64 MSI の絶対パスを指定します。次の例ではダウンロード先を自分の環境に合わせて変更してください。

```sh
GIMEX_MSI="$HOME/Downloads/GoogleJapaneseInput64-3.35.6350.0.msi" \
  docker compose -f compose.yaml -f compose.msi.yaml up
```

MSI は読み取り専用でマウントされます。手動指定時は WinGet のハッシュ照合を省略します。導入後は通常の `docker compose up` に戻せます。既に導入済みの場合、別の MSI を指定しても上書きされません。

## 導入に失敗した場合の修復

Broker、Converter、`system.reg` のいずれかが欠けていれば、次の起動で自動的に再導入します。ファイルが残っているのに接続できない場合は、同じボリュームに再導入してデモを起動できます。

```sh
docker compose stop
docker compose run --rm --service-ports gimex --repair
```

手元の MSI を使う場合は、2 行目を次のコマンドに置き換えます。

```sh
GIMEX_MSI="$HOME/Downloads/GoogleJapaneseInput64-3.35.6350.0.msi" \
  docker compose -f compose.yaml -f compose.msi.yaml run --rm --service-ports gimex --repair
```

確認後は Ctrl+C で終了し、次回から `docker compose up` に戻します。修復でも直らず、**変換履歴を含む専用環境を削除してよい場合だけ**、`docker compose down -v` の後に `docker compose up` で初期化します。

## うまく動かないとき

- **起動しない**　`docker compose version` で Compose v2 を確認します。ポートが使用中なら上記の方法で変更してください。
- **画面が開かない**　`docker compose logs --tail=80 gimex` で「準備完了」と URL を確認します。初回のビルドと Wine の初期化には数分かかることがあります。
- **自動取得に失敗する**　コンテナから GitHub と `dl.google.com` に接続できるか確認します。SHA-256 が一致しないファイルは使わず、必要に応じて公式 MSI を別途入手してください。
- **日本語にならない**　エディタをクリックして Ctrl+Space で入力を切り替えます。別のターミナルで `docker compose exec gimex gimex convert nihongo` を実行すると、変換エンジン単体を確認できます。
