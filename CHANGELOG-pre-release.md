# uim-atok 公開前の開発版の変更履歴（0.1.3〜0.6.0）

GitHub で公開する前に、手元で版を重ねた開発版の記録です。これらの版は公開の場では配布していません。
公開してからの変更は `CHANGELOG.md` にあります。

## 0.6.0

- deb パッケージにした（[deb パッケージで入れる](docs/deb.md)）：`uim-atok`、`uim-atok-direct`、`uim-atok-iiimd`、`uim-atok-aux`、
  `atokx3-installer`（`debian/`）。
- `atokx3-install`：ATOK X3 のメディアから ATOK X3 と IIIMF のパッケージ（`atokx3`、`atokx3-gui`、`atokx3-iiimf-client`、
  `atokx3-iiimf-server`）を作り、ローカルの apt リポジトリに置いて入れる。`--build-only` なら作るだけ。
- メディアと更新モジュールの探し方を `tools/atokx3-media.sh` に分け、`install-system.sh` と `atokx3-install` で共有した。
  `install-system.sh` にもメディアの最上位のディレクトリを渡せるようにした。
  ATOK X3 がパッケージで入っているときは、`install-system.sh` は tarball を展開しない。
- `uim-atok-tool`：`uim-atok-gtkfix.so` を `LD_PRELOAD` に入れるのを、`uim-atok-aux` を起動する直前にした。
  0.5.2 から、そのあとで動く `sed` などの amd64 のコマンドが「wrong ELF class」の行を出していた。
  direct 方式のエンジンにも読ませていた（害は無いが、要らない）。
- helper、`uim-atok-aux` のビルドが `CPPFLAGS` と `LDFLAGS` を使うようにした（パッケージの hardening のため）。
- man ページ（`atokx3-install`、`uim-atok-tool`）。
- パッケージは amd64 の Debian 13 からのクロスビルド（`dpkg-buildpackage -a i386`）でも作れる（[ATOK X3 なしでのビルド](docs/build.md)）。
- uim-atok のパッケージを先に `dpkg -i` して設定が見送られていても、`atokx3-install` が ATOK X3 のパッケージと一緒に設定する。
  `atokx3-installer` の postinst は、次に `atokx3-install` を実行するよう表示する。`uim-atok` は `Multi-Arch: foreign`
  （i386 のパッケージからの Recommends を満たすため）。
- helper、エンジン、`atok.scm` の動作は 0.5.5 と同じ。

## 0.5.5

- ATOK X3 なしでビルドできるようにした（[ATOK X3 なしでのビルド](docs/build.md)）：`tools/fetch-iiimf.sh`（Debian の im-sdk 12.3.91 を取って展開）、
  `tools/build-binaries.sh`、GitHub Actions の `.github/workflows/build.yml`、`.gitignore`。
- iiimd 方式の helper と `uim-atok-aux` が、ビルドに使った IIIMF の場所を RUNPATH として持たないようにした（`-rpath` を `-rpath-link` に）。
  実行時は i386 の標準の場所（`/usr/lib`）から ATOK X3 の IIIMF を読みます。
- IIIMF のヘッダに `HAVE_STDINT_H` を渡すようにした（Debian のヘッダでは、これが無いと `uim-atok-aux` がビルドできない）。
- README の注釈の項に、スクロールのしかたを足した。
- helper、エンジン、`atok.scm` の動作は 0.5.4 と同じ。

## 0.5.4

- `install-system.sh --gtk216 パス`：ジャストシステムの GTK+ 2.16 対応モジュール（`atokx3gtk216.tar.gz`）を入れる（指定したときだけ）。
  中身が GTK+ 2.16 対応の `jsgtkext.so` 1 個でなければ中止する（[ATOK X3 の更新モジュール](docs/updates.md)）。
- helper、エンジン、`atok.scm` は 0.5.3 と同じ（版の表示だけ変わった）。

## 0.5.3

- `install-system.sh --update パス`：アップデートモジュールの場所を TARBALL_DIR とは別に指定する（メディアの CD を渡すときなど）。
  TARBALL_DIR なしで使うと、入っている ATOK X3 にアップデートモジュールだけを入れる。
- uim の候補ウィンドウの注釈で、単漢字情報を詰めた（桁をそろえる空白、値の無い行、空行を取り、辞書の名前を最後に。[ATOK パレット](docs/palette.md)の注釈の項）。
  uim の注釈の窓が固定の大きさのため、下が切れて見えていた。
- 注釈に、辞書の属性付きのタグ（「異体字：<A href="亞">亞」のようなリンク）が残っていたのを取るようにした（0.4.5 から）。
- 両方の helper とエンジンが変わった。`atok.scm` は 0.5.2 と同じ。

## 0.5.2

- iiimd 方式：README の「セキュリティ」の誤りを直した（メディアの iiimd は名乗りを接続の相手の uid と照合する）。
- `install-system.sh`：
  - iiimd は、接続の相手を確かめるもの（メディアの js1）だけを入れる。更新モジュールの js3 は飛ばし、それしか無ければ中止する。
    入っている `/usr/bin/iiimd` が js3 なら警告する。
  - ジャストシステムのアップデートモジュール（`atokx3up2.tar.gz`、または中の `atokxup-20*.i386.tar.gz`）があれば、その ATOK の部分を入れる（[ATOK X3 の更新モジュール](docs/updates.md)）。
  - 同じ名前の tarball が複数あるとき、置いてあるディレクトリではなくファイル名の版で選ぶようにした（0.5.1 までは、パス全体で比べていた）。
  - オプションの書き方をそろえた。`--aux` は値を取らず、libpangox の入れ方は `--pangox binary|build`。
    値を取るオプションはどれも `--opt 値` と `--opt=値` のどちらでも書ける。`--aux=build` などの古い書き方も使える。
- 設定 `atok-palette-window?`（`#f` でパレットの窓を出さない）と `atok-status-window?`（`#t` で入力位置に状態の窓）。ATOK 20.0.3.0 が要る。
  `uim-atok-tool --palette-window on|off`、`--status-window on|off`。
- `atok.scm` が変わったので `install-user.sh` が要る。

## 0.5.1

- ATOK 自身の解説と同音語用例の窓、縦型表示の ATOK パレットが、GTK+ 2.15 以降でも正しく出るようにした（[解説と同音語用例の窓](docs/windows.md)）。
  ATOK の窓のプログラムに `uim-atok-gtkfix.so` を `LD_PRELOAD` で読ませます。ATOK のファイルは書き換えません。
  原因は GTK+ 2.15 の GtkBox の変更で、ジャストシステムの GTK+ 2.16 対応モジュールでも直ります。
- 設定 `atok-gtk-fix`（既定 `'auto`：対応モジュールが入っていなければ読ませる。`#t`：いつも。`#f`：読ませない）と、`uim-atok-tool --gtk-fix`。
- `atok-native-windows?` の既定を `#t` にした（同音語用例と解説も ATOK 自身の窓で出す）。0.5.0 の既定は `'candidates` で、今も選べます。
- `install-system.sh --aux` が `/usr/local/lib/uim-atok/uim-atok-gtkfix.so` を入れる。

## 0.5.0

- ATOK パレットが出ている入力欄で、ATOK 自身の候補ウィンドウを入力位置に出せるようにした（[ATOK 自身の窓](docs/windows.md)）。
  uim にパッチを当てる必要があります（`uim-patch/`。GTK+ 3 の入力モジュールと uim-xim、X のとき）。改造していない uim では 0.4.5 と同じです。
- 設定 `atok-native-windows?`（既定 `'candidates`：候補ウィンドウだけ。`#t`：同音語用例と解説も。`#f`：0.4.5 と同じ）。
- helper の要求に入力位置（` @ X Y 幅 高さ 種類`）と `spot`、応答に `atokwin`、`hello` に `spot` を加えた。中継に `RELAY_SPOT`（版 2）。
  `uim-atok-aux` は入力位置を ATOK の補助オブジェクトに返し、位置が変わったら ATOK の窓の表示の命令を渡し直す。
  古い `uim-atok-aux` は `RELAY_SPOT` を無視します（窓は画面の左上に出ます）。
- `atok.scm` が変わったので、`install-user.sh` が要ります。direct 方式では、更新後にログインし直すのが確実です。

## 0.4.5

- ATOK パレットが出ている入力欄で、ATOK の同音語用例（End）、解説（単漢字情報）、ATOK の注記（「《今日の日付》」など）を、
  uim の候補の注釈として出すようにした。uim の候補ウィンドウが、選んでいる候補の注釈を横に出します（[ATOK パレット](docs/palette.md)）。
- 解説を出すために、ATOK の補助オブジェクトが ATOK に尋ねていたことを、helper（direct 方式ではエンジン）がするようにした。
- helper の応答の cand に notes を加えた。`atok.scm` が変わったので、0.4.4 から更新したあとは `install-user.sh` が要ります。
  `atok.scm` と helper の片方だけが古くても動きます（注釈が出ないだけです）。

## 0.4.4

- ATOK パレットが出ている入力欄で、ATOK 自身の候補ウィンドウが画面の左上に出ていたのを直した（実機での報告）。
  helper（direct 方式ではエンジン）がその中身を読み取り、0.4.2 までと同じく uim の候補ウィンドウで入力位置に出す。
  その横に出ていた同音語用例と解説のウィンドウ（表示も崩れていた）は出さない（[ATOK パレット](docs/palette.md)）。
- 0.4.3 では、Space を続けて押すと ATOK 自身の候補ウィンドウの追随が遅れたり 1 つ飛んだりしていた（実機での報告）。
  0.4.4 では uim の候補ウィンドウになり、キーごとの helper の応答で書き換わります
  （Xvfb では Space を 60 ms ごとに押しても追随しました。ATOK 自身の候補ウィンドウが遅れた原因は調べていません）。
- `relay/atokwin.h` を加えた。`atok.scm` と `uim-atok-aux` は 0.4.3 と同じ（`uim-atok-aux` は版の表示だけ変えた）。
- 0.4.3 から更新したあとは、アプリを起動し直してください（`install-user.sh` は不要）。
  direct 方式では 0.4.3 のエンジンが残っていると直りません。ログインし直すのが確実です。

## 0.4.3

- ATOK パレット（ATOK のツールバー）を、ATOK を使う入力欄にフォーカスがある間、出すようにした（実機での要望）。
  0.4.2 までは、ATOK のウィンドウを開いている間だけ、`uim-atok-aux` 自身の入力コンテキストの状態で出ていました。
  パレットはフォーカスのある入力欄の状態を示し、［ATOK］ボタンやメニューの操作はその入力欄に効きます（[ATOK パレット](docs/palette.md)）。
  `uim-atok-aux` に palette モード（X ディスプレイごとに 1 個常駐）、helper とエンジンにその中継（`relay/auxrelay.h`）を加えた。
  `~/.uim` の `atok-palette?` で切れます。
- パレットが出ているときは、Ctrl+F12 / F7 / F11 とツールバーのメニュー（ATOK が ON のとき）を ATOK に渡し、ATOK 自身がウィンドウを開く。
- 入力欄がフォーカスを得た時点で ATOK のコンテキストを作るようにした（パレットを出すため。`atok-palette?` が `#f` なら 0.4.2 までと同じく最初のキーで）。
- iiimd 方式の helper：iiimd に名乗る X ディスプレイを、ライブラリの既定の「:0.0」からアプリケーションの `DISPLAY` にした
  （ATOK のパレットのプログラムと同じ IIIMF のデスクトップに入るため）。
- helper の要求に `state` を加え、応答に `palette`、`hello` の応答に `aux-relay` を加えた。direct 方式の helper はエンジンに `display` を送る。
  0.4.2 の `atok.scm` は、これらを使わずに 0.4.2 と同じく動きます。
- `uim-atok-tool palette`、`UIM_ATOK_TOOL_VERBOSE`（環境変数。`--verbose` と同じ）、`uim-atok-aux --idle`。
- 0.4.3 を入れたあとは、ユーザーごとに `install-user.sh` をやり直してアプリを起動し直してください（`atok.scm` が変わったため）。
  direct 方式では、0.4.2 のエンジンが残っているとパレットは出ません。ログインし直すのが確実です。

## 0.4.2

- 文字パレットで［確定］した文字が、アプリケーションのウィンドウに切り替えるまで入らなかったのを直した（実機での報告）。
  uim を GTK+ の入力モジュールとして使っているアプリケーションには、押したその場で入ります。
  `uim-atok-aux` が uim-helper-server を通して知らせ、`atok.scm` が helper に取りに行きます
  （「ATOK のプロパティと単語登録」の「仕組み」）。XIM と Qt のアプリケーションでは 0.4.1 と同じく、戻ったときに入ります。
  `~/.uim` の `atok-tool-commit-at-once` で変えられます。
- 文字が入る先を、パレットを開いたアプリケーション（開いたときの入力欄）に決めた。
  0.4.1 では、［確定］のあと最初にフォーカスを得たかキーを打ったコンテキストに入っていました。
  uim-xim が動いていると、パレット自身の入力欄（［コード］など）がそれに当たりえました（実際にそうなるところは確かめていません）。
- `uim-atok-aux`：起動したアプリケーションから引き継いだファイル記述子を閉じる。
  0.4.1 までは、ATOK のウィンドウが開いている間、アプリケーションと helper の間のパイプを `uim-atok-aux` と ATOK のプログラムが持ったままで、
  アプリケーションを先に閉じても helper が終了しませんでした（ATOK のウィンドウを閉じると終了していました）。
- iiimd 方式：1 分以上前に預かって行き先のなかった文字が、次の［確定］の文字と一緒に入ることがあったのを直した。
- `test/gtkview.c`（文字が入った時刻と、そのときウィンドウが前面だったかを記録する GTK3 のテキスト欄）。
- helper の要求に `auxowner` と `poll` を加えた。0.4.1 までの `atok.scm` はこれらを送らず、動作は 0.4.1 と同じです。
  0.4.2 の `atok.scm` が 0.4.1 の helper にこれらを送ったときは、エラーを表示せず、0.4.1 と同じ動作になります。
- 0.4.2 を入れたあとは、ユーザーごとに `install-user.sh` をやり直してアプリを起動し直してください（`atok.scm` が変わったため）。
  ログインし直すのが確実です。

## 0.4.1

- 文字パレットで［確定］した文字が入力されなかったのを直した（実機の動画での報告）。原因は 2 つ：
  - `uim-atok-aux` がアプリケーションのウィンドウの代わりに渡していた X のウィンドウが、画面に出ていない（unmap の）ものだった。
    ATOK の常駐プログラムはそのウィンドウの状態を X サーバに尋ねたところで止まっていた。見えないウィンドウ（InputOnly）を出すようにした。
  - その先で ATOK が確定する先は `uim-atok-aux` のコンテキストで、0.4.0 はそれを捨てていた。
    アプリケーションに届ける経路を足した（「ATOK のプロパティと単語登録」の「仕組み」）。direct 方式はエンジンの中、iiimd 方式は helper と `uim-atok-aux` の間。
- `uim-atok-aux`：補助オブジェクトの各クラスに、コンテキストがフォーカスを得たことを伝える（IIIMF のクライアントがしていること）。
- `--trace-aux` のログに、IIIMP の要求の種類と、確定した文字数（文字そのものは書かない）を加えた。
- `test/uimtest.c` に `L`（Ctrl+F11）と `F`（フォーカスを外して戻す）。
- helper と `atok.scm` の間のプロトコルは変わっていません。`atok.scm` も 0.4.0 と同じです（`install-user.sh` のやり直しは不要。
  アプリケーションは起動し直してください。古い helper が動いたままになるためです。
  direct 方式のエンジンは、uim を使っているアプリケーションをすべて閉じてから 30 秒たつと終了し、次の起動で新しいものになります）。

## 0.4.0

- ATOK 自身のウィンドウ（プロパティ、単語登録、文字パレット）を開けるようにした。
  - `aux/uim-atok-aux`：ATOK の X 補助オブジェクトを載せる小さな IIIMF クライアント。
  - `tools/uim-atok-tool`：方式に合わせてそれを起動するコマンド。
  - direct 方式のエンジンに IIIMP の受け口（`helper-direct/iiimp.c`）を足した。ATOK の GUI プログラムが自分でサーバに接続するためです。
  - `atok.scm`：Ctrl+F12、Ctrl+F7、Ctrl+F11 で `uim-atok-tool` を起動する（`atok-tool-keys?`）。ツールバーに「ATOK」のメニュー。
    `uim-atok-tool` が入っていないときの動作は 0.3.6 と同じです。
- `install-system.sh --aux[=binary|build]`：0.3.6 までの `--aux-libs` に、上の 2 つのプログラムと
  IIIMF のクライアントライブラリの展開を加えたもの。`--aux-libs` の名前も使えます。iiimd 方式を入れなくても使えます。
- direct 方式の helper に `--start-engine`（エンジンを起動して IIIMP のソケットのパスを出す）、
  `--trace-aux`（ATOK とそのウィンドウの間の受け渡しをログに書く）を加えた。
- `test/uimtest.c` に `O`（Ctrl+F12）と `W`（Ctrl+F7）、`STEP_MS` の入った `test/wltest.c`（0.3.6 のあとの変更）、`test/iiimp-fuzz.py`。
- 0.4.0 を入れたあとは、ユーザーごとに `install-user.sh` をやり直してアプリを起動し直してください（`atok.scm` が変わったため）。

## 0.3.6

- 候補の番号を、位置から作るのをやめ、ATOK が付けたものをそのまま表示するようにした。
  ATOK は各ページの最後に「0 番」の行（省入力候補）を出す。候補が 9 件に満たないページでは、
  この行が「2」などと表示され、表示どおりのキーを押しても選べなかった
  （たとえば 2 を押すと、選択中の候補が確定して「２」が入力された）。
  クリックも同じ理由で、短いページの最後の行を選べなかった。
- helper の応答の cand に labels を加えた。atok.scm と helper の片方だけが古くても動く
  （番号は位置から作ったものになる）。
- `test/uimtest` に、ページ内の位置を指定して候補をクリックする `@N` を加えた。

## 0.3.5

- `install-system.sh --build chroot|host` を加えた。既定は `chroot` で、helper（と、`--aux-libs=build` のときの libpangox）を
  使い捨ての i386 環境の中でビルドする。いまの環境にコンパイラが要らなくなった。
  `--build host` は 0.3.4 までと同じで、いまの環境でビルドする。
- 変換の動作は 0.3.4 と同じ。

## 0.3.4

- `install-system.sh --aux-libs=build` を加えた。libpangox を Debian 11 のソースパッケージから
  i386 向けにビルドして入れる。`--aux-libs`（`--aux-libs=binary`）は 0.3.3 と同じで、Debian 11 のパッケージをそのまま入れる。
- 変換の動作は 0.3.3 と同じ。

## 0.3.3

- `install-system.sh` が ATOK X3 と IIIMF のファイルを書き換えないようにした。
  0.3.2 までは `patchelf` で、`/opt/atokx3/lib/client` のファイルから libpangox への依存を、
  libnsl が無い環境では iiimd から libnsl への依存を外していた。
  libnsl.so.1 は libc6:i386 に入っているので、iiimd はそのまま動く。
  以前の版で入れた環境は、tarball のディレクトリを付けて実行し直すと元のファイルに戻る。
- `install-system.sh --aux-libs` を加えた。ATOK 自身の GUI プログラムがリンクしている
  ライブラリ（GTK+ 2、Pango、libpangox の `:i386` 版）を入れる。既定では入れない。
- `install-system.sh` が make を入れていなかったのを直した（最小構成の Debian 13 でビルドの段階で止まった）。
- `install-system.sh` が iiimd のデータの置き場所 `/var/lib/iiim` を作るようにした。
  これまでは systemd のユニットだけが作っていたので、systemd の無い環境で iiimd を手で起動すると
  ディレクトリが無く、iiimd 方式の helper が応答を待ち続けた。
- README とソースのコメントで、ATOK そのものについての記述を、外から観察した挙動の書き方に改めた。
- Debian 13.7 のユーザーランド（GCC 14.2.0-19、glibc 2.41、uim 1.9.6）で両方式を確かめた。
- 変換の動作は 0.3.2 と同じ。

## 0.3.2

- `LICENSE` を加えた（uim と同じ 3 条項 BSD。im-sdk 由来のファイルは元のライセンスのまま）。
  自前の各ファイルに著作権表示とライセンスの識別子を入れた。
- README に「ライセンス」と「Claude の使用について」を加えた。
- `install-system.sh` が `LICENSE` も `/usr/local/share/doc/uim-atok/` に置く。
  アンインストールの手順に、このディレクトリの削除が抜けていたのを足した。
- 動作は 0.3.1 と同じ。

## 0.3.1

- direct 方式の helper が GCC 14（Debian 13）でビルドできなかったのを直した。
  `iml/SunIMConf.c` の `dlsym()` の戻り値のキャストが変数の型と合っておらず、
  GCC 14 ではエラーになる（GCC 13 までは警告）。
- im-sdk 由来のソース（`helper-direct/iml/`、`test/canna/build.sh` の `CannaLE.c`）を
  `-std=gnu99` でビルドするようにした。C23 ではエラーになり（GCC 14 の `-std=gnu23` で確認）、GCC 15 は C23 が既定のため。
- 動作は 0.3.0 と同じ。

## 0.3.0

2 つの方式を同梱した版です。

- iiimd 方式（0.1.4 の helper）を `uim-atok-helper-iiimd`、
  direct 方式（0.2.0 の helper）を `uim-atok-helper-direct` として両方入れた。
  `atok-backend` で選ぶ。
- `install-system.sh` に `--backend direct|iiimd|both` を加えた。
  systemd が動いていない環境では、ユニットを置くだけにした。
- `migrate-userdata.sh` で、学習データを両方向に複写できるようにした。
- direct 方式のエンジン：
  - プリエディット、ステータス、候補の扱いを IIIMF クライアントライブラリに合わせた。
    閉じる命令（DONE）では文字列を忘れない。0.2.0 は、閉じたあと同じ文字列で開き直すと表示が空になった
    （ATOK では起きない。Canna LE で見つかった）。
  - 空のステータス文字列を返さないようにした。
  - LE のロードが済んだら、LE が stderr に出すものを捨てるようにした。
  - `--le`（別の LE をロードする）と `--le-stderr` を加えた（試験用）。
- iiimd 方式の helper に `--im`（別の LE を選ぶ）を加えた（試験用）。
  `hello` の応答に `(engine . iiimd)` を加えた。
- `test/difftest.py` と `test/canna/` を加えた。

## 0.2.0

iiimd を使わない構成（direct 方式）のテスト実装です。

- ATOK の LE（atokx3.so）を、ユーザーごとのエンジンプロセスに直接ロードするようにした。
- helper は、アプリとエンジンの間で要求と応答を中継するだけになった。
  エンジンが無ければ起動し、消えたら次の要求で起動し直す。
- 学習データをホームの下（`~/.local/share/uim-atok/`）に置くようにした。
- IIIMF のトリガーキー（全角/半角、Alt+全角/半角、Ctrl+Space）をエンジンが処理するようにした。
- OFF にしたとき、ATOK が候補窓に残したメッセージを消すようにした。
- `test/helpertest.py` を加えた。

## 0.1.4

ATOK X3 と iiimd の実物で確認し、見つかった点を直した版です。

- uim の ON/OFF を、ATOK の変換モードに合わせるようにした。
  helper の応答に `(mode . #t|#f)` を加えた。
- OFF にする前に、入力中の文字を確定するようにした。
  0.1.3 までは、入力中に全角/半角を押すと文字が消え、表示は ON のまま ATOK は OFF になった。
- `%` を Shift+5 として送るようにした。
  0.1.3 の送り方では、Shift 状態を伝えないブリッジで「５」になった。
- helper の終了時に、コンテキストを先に破棄するようにした。
  0.1.3 までは、アプリの終了後も helper が 20 秒残った。
- サンドボックスから `~/.iiim` の許可を外した。同梱のライブラリはそこに何も書かない。
- iiimd を `-nodaemon` で起動するようにした（`-d` はデバッグモードだった）。
  出力を捨てる設定も外した。
- [セキュリティ](docs/security.md)を、実物で確かめた内容に改めた。

## 0.1.3

- helper を Landlock で隔離し、TCP での接続を拒否するようにした（README の「セキュリティ」参照）。
- `/run/iiim` を 0750（グループ `iiim`）にし、iiimd を `PrivateNetwork=yes` で動かすようにした。
- `install-system.sh`：tar がディレクトリへのシンボリックリンクを置き換えないようにした。
  所有者を root にした。
  apt がパッケージを削除する場合は中止するようにした。
- コンテキスト ID を再利用しないようにした。
  iiimd や helper の再起動後に、別の入力欄の内容が混ざることがあった。
- 再接続を helper に一本化した（ライブラリの自動再接続を無効化）。
  `new`、`free`、`reset` でも切断を検出する。
- アプリからの reset のあと、変換モードを送り直すようにした。
  何も入力していないときの reset は iiimd に送らない。
- `%` を ATOK に送るようにした。
- キャレットがプリエディットの先頭にあるとき、カーソル位置を返すようにした。
- `~/.uim` での設定が、atok.scm の読み込みで上書きされないようにした。
- `--server` にディレクトリとソケットのどちらを書いても通るようにした。文書の例を直した。
- helper が終了しているとき、パイプに書く前に検出するようにした（SIGPIPE 対策）。
- helper は起動時に、アプリから引き継いだファイル記述子を閉じる。
- アンインストール手順の `xargs` に `-d '\n'` を付けた。
