# gimex

**Experimental Linux IME frontend for the official Windows version of Google Japanese Input, running through Wine.**

gimex は、Google 日本語入力の公式 Windows 版に含まれる Converter を Wine 上で起動し、Linux の **Fcitx5** または **IBus** から利用するための実験的なプロジェクトです。公式 Converter と名前付きパイプ経由で通信するため、Google 製の実行ファイルや辞書は本リポジトリには含めません。利用者自身が公式 Windows 版インストーラを用意する必要があります。

### 現在の機能

- **Fcitx5:** ひらがな入力、未確定文字列、予測候補、候補選択、文節移動・長さ変更、確定・取消、直接入力への切り替え
- **IBus:** ローマ字の未確定表示、候補一覧の表示・選択・確定（Fcitx5 版より機能は限定的）
- **CLI:** 公式 Converter の動作確認（`gimex convert`）、セッション実行、Wine 環境の診断
- **調査用:** Wine 上の 64 ビット TSF テキストサービス登録と互換性の診断

### 対応状況と注意

**Proof of Concept / Experimental:** 日常使用の安定性は保証していません。主な確認環境は Ubuntu 24.04 x86_64、X11、Wine 11.0 / 12.0-rc1 です。ネイティブ Wayland は未検証であり、Fcitx5 と IBus の対応範囲にも差があります。公式 Windows 版 Google 日本語入力の TSF を Wine 内の Windows アプリで直接使えるようにする機能は、Wine 側の互換性問題により未完成です。

> **Unofficial project:** This project is not affiliated with, endorsed by, or supported by Google. Google Japanese Input is a trademark of Google LLC. No Google Japanese Input binaries, dictionaries, or installer files are distributed with this repository. Users must obtain the Windows installer from Google's official distribution source and comply with any applicable terms.

## ビルドと実行

Linux x86_64、X11、Wine 11.0 以降の新 WoW64、Python 3.11 以降、
Make、x86_64 向け MinGW-w64 が必要です。Wine の実行ファイルは
`GIMEX_WINE` で指定できます。Google のインストーラは利用者が用意します。
[Google 公式配布ページ](https://www.google.co.jp/intl/ja/ime/)

```sh
make
prefix="$HOME/.local/share/gimex/wine"
./gimex install --prefix "$prefix" --installer /path/to/GoogleJapaneseInput64.msi
./gimex diagnose --prefix "$prefix"
./gimex run --prefix "$prefix" -- notepad.exe
```

`install` は prefix を Windows 10 に設定し、MSI または EXE を実行します。
prefix 内の `gimex-install-*` に Wine の版、インストーラ名、SHA-256、
終了コードを保存します。MSI の場合は詳細ログも保存します。
終了コードが 0 の場合も診断を実行し、Google の COM クラスをロードでき、
日本語 TSF プロファイルが存在して有効である場合に成功を返します。
診断は入力先アプリのスレッドでの有効化や文字変換までは検査しません。

`run` は指定した prefix でアプリを起動します。ホスト側の XIM を使わない
ように Wine に `XMODIFIERS=@im=none` を渡します。

## 確認した互換性の問題

Ubuntu 24.04 x86_64、Xvfb、WineHQ の Wine 11.0 と 12.0-rc1、新規
WoW64 prefix で、Google Japanese Input MSI 3.35.6350.0 を調べました。
[WinGet パッケージのマニフェスト](https://github.com/microsoft/winget-pkgs/blob/master/manifests/g/Google/JapaneseIME/3.35.6350.0/Google.JapaneseIME.installer.yaml)

両方の Wine で、MSI の `RegisterTIP64` に使われるカスタムアクション DLL
が `input.dll` をロードできず、Win32 エラー 126 が発生します。DLL の
インポートテーブルには `InstallLayoutOrTip`、`InstallLayoutOrTipUserReg`、
`SetDefaultLayoutOrTip` があります。MSI が成功を返す場合も登録に失敗します。

完全な動作には Wine 側でこれらの入力プロファイル API の互換実装と検証が
必要です。登録後は対象アプリのスレッドで Google の TSF プロファイルが
有効になったことを確認し、`にほんご` の未確定表示、`日本語` の候補選択と
確定、取消、直接入力への切り替え、フォーカス移動、再起動後の入力を検証します。

## 公式 Converter を直接呼び出す

MSI がファイルを配置済みなら、TSF 登録に失敗した prefix でも
`convert` を試せます。公式 Broker の `prelaunch_processes` モードで
Converter を起動し、Win32 クライアントが名前付きパイプ経由で変換します。

```sh
make
./gimex convert --prefix "$prefix" nihongo
# 日本語
```

入力は小文字の ASCII ローマ字 1〜64 文字です。新しい変換セッションで
ひらがな入力に切り替え、Space と Enter を送って確定文字列を UTF-8 で
出力します。候補選択 UI や Windows アプリへの入力は、このコマンドの対象外です。

IPC は公開 Mozc のスキーマに基づきます。公式版 3.35.6350.0 の
`session.ipc` では 40 桁のパイプキーを確認しました。公開 Mozc の実装は
32 桁です。公式 Converter を直接実行した場合は Wine 11.0 上で終了コード 3
となったため、起動は製品付属の Broker に任せています。
[IPC スキーマ](https://github.com/google/mozc/blob/master/src/ipc/ipc.proto) ·
[変換コマンドのスキーマ](https://github.com/google/mozc/blob/master/src/protocol/commands.proto)

## Linux アプリの入力と候補選択（IBus）

Ubuntu 24.04 では、Wine と公式 MSI に加えて以下のパッケージが必要です。

```sh
sudo apt install make gcc-mingw-w64-x86-64 ibus python3-gi gir1.2-ibus-1.0 fonts-noto-cjk
make
prefix="$HOME/.local/share/gimex/wine"
./gimex install --prefix "$prefix" --installer /path/to/GoogleJapaneseInput64.msi --converter-only
```

既に `gimex convert` が成功する prefix なら、再インストールは不要です。
デスクトップセッションで IBus がまだ動いていなければ `ibus-daemon -drx`
で起動し、次のコマンドを実行します。

```sh
/usr/bin/python3 ./gimex ibus --prefix "$prefix"
```

別の端末で `ibus engine gimex` を実行します。IBus に接続している入力欄で
`nihongo` と打って Space を押すと、公式 Converter の候補が表示されます。
上下キー・Space・Page Up/Down で移動し、Enter・数字キー・マウスで確定できます。
Escape で候補を閉じ、もう一度押すと入力を取り消します。
Wine の起動中は、候補欄の代わりに「変換中…」が表示されます。

候補を開く前の未確定表示はローマ字です。対象アプリが IBus に接続している
必要があります。現在の受け入れ試験は X11 上の IBus 入力コンテキストを使用し、
Wayland、Windows アプリ内の TSF、連文節の編集は対象外です。

## Fcitx5

Fcitx5 用のネイティブアドオンです。アプリの入力欄ごとに公式 Converter の
セッションを保持し、キー入力に合わせてひらがなの未確定文字を表示します。
予測候補、変換中の文節と選択位置、候補のページ、確定文字列は Converter の
応答から表示します。候補は数字キー・マウスで選べます。Shift＋左右で
文節の長さを変更し、左右で対象文節を移動します。半角／全角キーで直接入力と
ひらがな入力を切り替えられます。パスワード欄と機密入力欄は入力を通過させます。

### Ubuntu 24.04 に導入

```sh
sudo apt install fcitx5 fcitx5-config-qt fcitx5-frontend-gtk3 fcitx5-frontend-gtk4 \
  libfcitx5core-dev libfcitx5config-dev libfcitx5utils-dev \
  cmake g++ make gcc-mingw-w64-x86-64 fonts-noto-cjk
make
cmake -S fcitx5 -B build/fcitx5 -DCMAKE_INSTALL_PREFIX="$HOME/.local" -DCMAKE_INSTALL_LIBDIR=lib
cmake --build build/fcitx5
cmake --install build/fcitx5
```

公式 MSI を `~/.local/share/gimex/wine` に導入済みなら、その prefix を
そのまま使えます。別の prefix は `GIMEX_PREFIX`、別の Wine 実行ファイルは
`GIMEX_WINE` で指定できます。Fcitx5 の起動環境にこれらの変数を設定してください。

Ubuntu の X11 でユーザー領域にインストールしたアドオンを読み込む例です。

```sh
export FCITX_ADDON_DIRS="$HOME/.local/lib/fcitx5:/usr/lib/$(gcc -print-multiarch)/fcitx5"
fcitx5 -rd
fcitx5-configtool
```

Fcitx5 の設定画面で **Google 日本語入力 (gimex)** を入力メソッドグループに
追加します。GTK の X11 アプリを個別に試すには `GTK_IM_MODULE=fcitx`、
XIM アプリには `XMODIFIERS=@im=fcitx` を指定します。WSLg で
`permission to bind input_method denied` が出る場合は、X11 用に
`env -u WAYLAND_DISPLAY fcitx5 -rd --disable=wayland,waylandim` で起動できます。
[Fcitx5 のセットアップ](https://www.fcitx-im.org/wiki/Setup_Fcitx_5) ·
[Wayland での設定](https://www.fcitx-im.org/wiki/Using_Fcitx_5_on_Wayland)

起動直後のキー入力までに Wine を立ち上げておくには、
`./gimex session --prefix "$HOME/.local/share/gimex/wine" </dev/null` を実行します。
現在の対応範囲は入力、予測、文節変換、候補選択、確定と取消です。
選択済みテキストの再変換、Linux 向け辞書編集画面、Linux 向け設定画面は
未実装です。ネイティブ Wayland の入力経路は未検証です。
