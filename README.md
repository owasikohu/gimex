# gimex

Linux の Fcitx5 から、Wine 上の Windows 版 Google 日本語入力を使う実験的なフロントエンドです。対象は x86_64 Linux と X11 です。

**導入済みの方は [v0.3.4 への更新手順](docs/update.md)** をご覧ください。Docker、deb、ソース導入別に変換履歴を引き継ぐ方法をまとめています。

## ブラウザで試す

x86_64 の Docker と Compose v2 があれば、ホストに Wine や Fcitx5 を入れずに試せます。初回はイメージをビルドし、[公式 MSI](#インストーラとライセンス) を自動取得します。

```sh
git clone https://github.com/owasikohu/gimex.git
cd gimex
docker compose up
```

**「準備完了」** が表示されたら [ブラウザで noVNC を開きます](http://localhost:6080/vnc.html?autoconnect=true&resize=scale)。エディタをクリックし、`nihongo` と入力して Space で「日本語」を選び、Enter で確定してください。

Ctrl+C で停止します。次回も `docker compose up` で起動できます。デモで入力できるのはコンテナ内のアプリです。

| 目的 | ガイド |
| --- | --- |
| ポート変更、手動 MSI、更新、ログ確認 | [Docker Compose](docs/docker.md) |
| 普段使う Linux アプリで入力 | [デスクトップへの導入と設定](docs/desktop.md) |
| ソースから導入、テスト、接続の仕組み | [開発・技術資料](docs/development.md) |

## 入力操作

| 操作 | キー |
| --- | --- |
| ひらがな入力・変換 | `nihongo` → 「にほんご」 → Space |
| 横並びの予測候補を選択 | Tab |
| 縦並びの変換候補を移動 | Space、上下、Page Up/Down |
| 表示中の候補を選択 | 選択中のページで 1〜9（テンキー対応）、またはクリック |
| 文節の移動・長さの調整 | 左右、Shift＋左右 |
| ひらがな・全角カタカナ | F6・F7 |
| 確定 | Enter |
| 変換を戻す・入力を取り消す | Escape、もう一度 Escape |
| 直接入力との切替 | 半角／全角 |

半角／全角を Fcitx5 自体の切替キーに設定している場合は、Fcitx5 の設定が優先されます。gimex 内で切り替える場合は Fcitx5 の切替キーを Ctrl+Space などに変更してください。

表示方向や装飾は Fcitx5 のテーマとアプリに依存します。予測段階の数字は通常入力です。Ctrl、Alt、Super のショートカットと、パスワード・機密欄として通知された入力はアプリに渡します。

## インストーラとライセンス

gimex は [BSD 3-Clause](https://github.com/owasikohu/gimex/blob/main/LICENSE) で公開しています。Google とは関係のない非公式プロジェクトです。Google 日本語入力本体・辞書・インストーラは同梱せず、gimex のライセンスの対象外です。[Google の利用規約](https://www.google.co.jp/intl/ja/ime/)を確認してから導入してください。

通常版と Docker 版は初回に同じ処理を実行します。[WinGet の YAML](https://github.com/microsoft/winget-pkgs/blob/master/manifests/g/Google/JapaneseIME/3.35.6350.0/Google.JapaneseIME.installer.yaml) から動作確認済みの **3.35.6350.0 (x64)** の URL と SHA-256 を読み、Google の `dl.google.com` から MSI を取得します。WinGet のハッシュと取得した MSI の SHA-256 がともに gimex の固定値に一致した場合のみ導入し、一時ファイルは終了時に削除します。最新版への自動更新は行いません。

手元の公式 MSI を指定するとダウンロードと WinGet 照合を省略します。オンラインインストーラの EXE は Wine 11 で異常終了したため対象外です。
