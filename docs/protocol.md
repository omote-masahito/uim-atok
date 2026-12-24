# helper のプロトコルとソース構成

`helper-direct/uim-atok-helper.c` の先頭コメントを参照してください（`helper-iiimd` も同じです）。
要求は `key ID KEYCODE KEYCHAR MODIFIER` などの 1 行で、
KEYCODE は IIIMF（Java VK）のコード、MODIFIER は shift=1、ctrl=2、meta=4、alt=8 です。
応答は 1 行の alist で、内容は consumed、mode、commit、preedit、cand、status です。
cand には、候補の文字列（items）と、ATOK が付けた番号（labels）が入ります。
注釈のある候補があるときは、cand に候補ごとの注釈（notes。無い候補は空文字列）が付きます。
mode は ATOK の変換モード（ON/OFF）で、uim 側はこれに合わせます。
エラーのときは `(code . no-server|lost-connection|invalid-context|failure)` が付きます。
コンテキスト ID は再利用しません。
`hello` の応答には `(sandbox . full|fs|none|off|unknown)` と `(engine . direct|iiimd)` が入ります。
`auxowner ID`（このコンテキストから ATOK のウィンドウを開く）と `poll ID`（このコンテキストあての確定文字列だけを返す）が加わりました。
`state ID`（状態を返すだけ。待っている確定文字列は取らない）が加わり、応答に `(palette . #t)`（このコンテキストのパレットが出ている）、
`hello` の応答に `(aux-relay . #t)`（パレットを中継する）が付くようになりました。
direct 方式の helper は、エンジンにつないだときに `display KEY`（アプリケーションの X ディスプレイ）を送ります。
ATOK パレットの中継のやりとりは `relay/auxrelay.h` の先頭に書いてあります。
コンテキストを指す要求の末尾に「` @ X Y 幅 高さ 種類`」（入力位置）を付けられるようになり、要求 `spot ID`、
応答の `(atokwin . #t)`（ATOK 自身の候補ウィンドウが出ている）、`hello` の応答の `(spot . #t)` が加わりました（[ATOK 自身の窓](windows.md)）。

## ソースの構成

- `LICENSE`：ライセンス。
- `CHANGELOG.md`、`CHANGELOG-pre-release.md`：変更履歴（公開してから、公開前の開発版）。
- `scm/atok.scm`：uim 側。両方式で共通。
- `helper-direct/`：direct 方式。
  - `uim-atok-helper.c`：helper（中継とエンジンの起動）。
  - `engine.c`：エンジン。LE の呼び出し、コンテキストごとの状態、クライアントの相手。
  - `fop_local.c`：LE のファイル操作。パスの付け替え。
  - `sandbox.c`：Landlock。
  - `compat.c`：`dlclose(NULL)` を無害にする。
    ATOK を載せたプロセスの終了時に ATOK のライブラリから呼ばれ、今の glibc では SIGSEGV になるためです。
  - `iml/`、`include/`：IIIMF の IML ライブラリ（im-sdk 12.3.91、MIT/X 系ライセンス）。
    出どころと手を入れた箇所は `helper-direct/iml/README` にあります。
  - `iiimp.c`：ATOK 自身のウィンドウのための IIIMP の受け口（0.4.0）。`engine.h` は `engine.c` との間の宣言。
- `helper-iiimd/`：iiimd 方式。
- `aux/`：`uim-atok-aux`（ATOK 自身のウィンドウを開き、ATOK パレットを受け持つ IIIMF クライアント）。
  `auxif.h` は X 補助オブジェクトとの間のインターフェース（im-sdk のものを書き起こした宣言）。
  `uim-atok-gtkfix.c` は ATOK 自身の窓に `LD_PRELOAD` で読ませる直し。
- `relay/auxrelay.h`：ATOK パレットの中継（helper・エンジンと `uim-atok-aux` の間）。3 つのプログラムで共有。
- `relay/atokwin.h`：入力位置の近くに出る ATOK の窓を中継せず、候補ウィンドウの中身を uim の候補にする。
  同音語用例、解説、ATOK の注記を候補の注釈にする（0.4.5）。入力位置が分かるコンテキストでは ATOK 自身の窓を中継する。
  エンジン、iiimd 方式の helper、`uim-atok-aux` で共有。
- `gnome-shell/`：フォーカスのある Wayland の窓の位置を `atok.scm` に知らせる GNOME Shell の拡張
- `uim-patch/`：uim に入力位置を入力メソッドへ渡す仕組みを足すパッチ（上流の master 向けと Debian 13 の 1.9.6 向け）と、
  1.9.6 を `/opt/uim-196` に入れる `build-uim-1.9.6.sh`。パッチは uim と同じライセンスです。
- `systemd/iiimd-atok.service`：iiimd 方式のユニット。
- `tools/`：インストールと学習データの複写、`uim-atok-tool`。
  `fetch-iiimf.sh` と `build-binaries.sh` は ATOK X3 なしでのビルド。
  `atokx3-install` は ATOK X3 のパッケージを作るコマンド、`atokx3-media.sh` はそれと `install-system.sh` が共有する、
  メディアと更新モジュールの探すためのスクリプト。
- `debian/`：deb パッケージ。`man/`：`atokx3-install` と `uim-atok-tool` の man ページ。
- `.github/workflows/build.yml`：GitHub Actions でのビルド、ATOK X3 の要らないテスト、パッケージ作りの確かめ（できたものは置かない）。
- `test/run-test.rb`：自動テスト（[ビルド](build.md#テスト)）。`test/scheme/` は `atok.scm` の単体テスト、
  `test/ruby/` は `atok.scm` と helper をプロセスとして動かすテスト。
- `test/`：`helpertest.py`（helper を手で動かす）、`difftest.py`（2 つの helper の比較）、
  `reset-atok-data.sh`（その比較のためのフック）、`canna/`（Canna LE での確認）、`uimtest.c`、`wltest.c`、`gtkview.c`、`desktop-test.sh`、
  `iiimp-fuzz.py`（direct 方式の IIIMP の受け口に壊れたメッセージを送る）。

## 関連資料

[README](../README.md) ／ [direct と iiimd の構成と比較](architecture.md) ／ [補助ウィンドウの仕組みと検証結果](aux-internals.md) ／ [パレットの中継と検証結果](palette-internals.md)
