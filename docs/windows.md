# ATOK 自身の候補窓を表示する

ATOK パレットが出ている入力欄で、ATOK 自身の候補ウィンドウ（ATOK X3 を IIIMF で使っていたときの、「候補」の見出しの窓）を、
入力位置のすぐ下に出せます。ATOK がその窓を出す位置を決めるには、アプリケーションの入力位置（テキストカーソル）が要ります。
それを知っているのは uim のブリッジ（GTK+ の入力モジュール、uim-xim など）だけで、uim 1.9.6 にも上流の 2.0.0 にも、
それを入力メソッドに渡す仕組みがありません。そこで uim に `uim_set_cursor_location()` を足すパッチを `uim-patch/` に入れました
（上流の master 向けと、Debian 13 の 1.9.6 向け。上流への pull request にする予定のものです）。
- 対応するブリッジは GTK+ 3 の入力モジュールと uim-xim のみ、Qt と GTK+ 4 は未実装

## 試し方（Debian 13）

```sh
cd uim-patch
./build-uim-1.9.6.sh            # ビルドに要るパッケージを入れ、apt-get source uim、パッチ、ビルド、/opt/uim-196 に入れる
/opt/uim-196/bin/uim-cursor-run gedit          # GTK+ 3 のアプリケーションをこの uim のモジュールで
pkill -x uim-xim; /opt/uim-196/bin/uim-xim &   # uim-xim をこの uim のものに（xterm や ATOK のダイアログ）
```

- システムの uim のパッケージは変えません。`/opt/uim-196` には libuim、Scheme のファイル、プラグイン、GTK+ 3 の入力モジュール、uim-xim などが入ります
  （GTK+ 2、Qt、uim-fep、uim.el、辞書ユーティリティは作りません）。`/opt/uim-196` を消せば元に戻ります。
- `apt-get source` には trixie の deb-src の行が要ります。展開済みのソースがあれば、そのディレクトリを引数に渡せます。
- `uim-cursor-run` は `GTK_IM_MODULE_FILE` を `/opt/uim-196` のモジュールの一覧に向けてから、コマンドを起動します。
- `/opt/uim-196` のプログラムとモジュールは、RUNPATH で自分のライブラリを見つけます。`LD_LIBRARY_PATH` は要りません。
- **`uim-1.9.6-require-gc.patch` より前に作った `/opt/uim-196` は、作り直してください。**
  `LD_LIBRARY_PATH` が設定されたアプリケーション（値は問いません）で、起動時に落ちることがあります。
  uim の Scheme 処理系の GC が、`require` で読み込み中のファイル名を使用中に回収するためです。
- uim-atok は`install-user.sh` をやり直してください（`atok.scm` が変わったため）。direct 方式では古いエンジンが残らないよう、ログインし直すのが確実です。

## Wayland のアプリケーションで使う（GNOME Shell）

Wayland のアプリケーションは、自分の窓が画面のどこにあるかを知りません。知っているのはコンポジターだけなので、
GNOME Shell の拡張 `uim-atok@omote-masahito.github.io` に教えてもらいます（`install-system.sh` か deb が入れます）。

```sh
gnome-extensions enable uim-atok@omote-masahito.github.io     # ユーザーごとに。入れた直後は、先にログインし直す
```

- GNOME Shell 48（Debian 13）用です。ほかの版では試していません。
- 改造した uim（上の「試し方」。位置の基準を渡すもの）が要ります。0.9.0 のパッチで作った uim は作り直してください。
- 拡張は、Wayland の窓にフォーカスがある間、`$XDG_RUNTIME_DIR/uim-atok/focus-window` に 1 行だけ書きます：
  `(PID X Y 倍率)`。窓のサーフェスの左上（Xwayland の座標）と、窓の 1000 画素が Xwayland の何画素かです。窓の題名や内容、入力は見ません。
- 拡張が無い、または止めているときは、`#f` と同じ（uim の候補ウィンドウ）です。
- 変換中に窓を動かすと、ATOK の窓は次のキーで追いつきます。
- `xwayland-native-scaling` を使っているとき、ATOK の窓と ATOK パレットは `Xft.dpi` に合わせて大きくなります（下の「窓の大きさ」）。

確かめたこと（headless の GNOME Shell 48.7、direct 方式、`test/gtkview.c`。gedit は 1 倍と 1.25 倍だけ）：
倍率 1、2、1.25（`scale-monitor-framebuffer`）、1.25 と 1.5（`xwayland-native-scaling` も）で、
候補ウィンドウと解説が文節の下に出る、次の文節に移る、窓を動かすと次のキーで追いつく。画面の下端では上に出る。
同じセッションの X11 のアプリケーション（`GDK_BACKEND=x11`）でも出る。
確かめていないこと：実機、複数のモニタ、GNOME 端末、ダイアログやポップオーバーの中の入力欄、iiimd 方式。

## 設定（`~/.uim`）

`atok-native-windows?`：

| 値 | 動作 |
|---|---|
| `#t`| ATOK 自身の候補ウィンドウ、同音語用例（End）と解説（単漢字情報など）の窓を入力位置に出す |
| `'candidates`| ATOK 自身の候補ウィンドウだけを出す。同音語用例と解説の窓は出さない |
| `#f` | 出さない。uim の候補ウィンドウに、同音語用例・解説・注記を注釈として出す |

ATOK 自身の候補ウィンドウを使っている間は uim の候補ウィンドウが出ないので、uim の注釈もありません。

`atok-gtk-fix`：ATOK 自身の窓のプログラムに、下の「解説と同音語用例の窓」の崩れを直す `uim-atok-gtkfix.so` を読ませるか。

| 値 | 動作 |
|---|---|
| `'auto`（既定） | 読ませる。ATOK の GTK+ 2.16 対応モジュールが入っていれば、崩れの直しは使わず、下の「窓の大きさ」だけ使う |
| `#t` | いつも読ませる（対応モジュールが入っていても害はありません） |
| `#f` | 読ませない |

ATOK パレットを出す常駐プログラムと、`uim-atok-tool` で開くプロパティなどの窓のどちらにも効きます。
変えたら、パレットの常駐プログラムを止めてください（`pkill -f 'uim-atok-aux.*palette'`。次にフォーカスを得たときに起動し直します）。
`uim-atok-tool` を直接使うときは `--gtk-fix auto|on|off` で指定できます（指定しなければ `~/.uim` の `atok-gtk-fix` に従います）。

## 解説と同音語用例の窓

GTK+ 2.15 以降（Debian 13 は 2.24.33）では、ATOK の解説（単漢字情報など）と同音語用例の窓は、
そのままでは中の文字が 1〜2 字ごとに折り返して並びます（解説は窓の左端に細く縦に、同音語用例は語ごとの細い列に）。
ATOK パレットを縦型表示に切り替えたときも、縦型の形のボタンが横に並びます。
ATOK 本来の構成（iiimx と xterm、iiimd）を同じ環境で動かしても同じで、uim-atok の中継のせいではありません。

外から観察したこと：

- ATOK の窓のプログラムが使う GTK+ の拡張（`/opt/atokx3/lib/client/jsgtkext.so`）には、子を縦にも横にも並べられる箱 `GtkJHVBox`（GtkBox の子）があります。
  これが初期化のときに `gtk_type_class()` で GtkVBox と GtkHBox のクラスを取り、その計算と割り当てで自分を並べているようです。
- GTK+ 2.15 の変更（GtkBox に向きの属性を足したもの。GNOME の bug 553573）で、GtkVBox と GtkHBox の計算と割り当ては GtkBox のものになり、
  インスタンスの向きの属性に従うようになりました。`GtkJHVBox` のインスタンスはその属性が既定の横のままなので、縦に並べたい所でも横に並びます。
- 確かめ方：Debian 5.0 lenny（GTK+ 2.12）では正しく出る。Debian 13 の上で GTK+ だけを入れ替えると、2.14.7 は正しく、2.15.5 以降は崩れる。
  2.15.5 をソースからビルドし、`gtkvbox.c` だけをこの変更の前のものに戻すと正しく出る。GtkBox の計算と割り当てに記録を入れると、`GtkJHVBox` が横向きで呼ばれていた。
- ジャストシステムが 2009 年に公開した「ATOK X3 for Linux Ubuntu 9.04（GTK+ 2.16）対応モジュール」（`atokx3gtk216.tar.gz`）は、
  `jsgtkext.so` を、向きを自分で設定するもの（`gtk_orientable_set_orientation` を呼ぶ）に置き換えます。これを入れると、直しなしで正しく出ます。

`uim-atok-gtkfix.so`（i386、`/usr/local/lib/uim-atok/`）は、`jsgtkext.so` が `gtk_type_class()` で GtkVBox か GtkHBox のクラスを取ったときに、
その写しを返します。写しの計算と割り当ては、インスタンスの向きをそのクラスのもの（GtkVBox なら縦、GtkHBox なら横）にしてから本物を呼びます。
GTK+ 2.14 までの GtkVBox・GtkHBox と同じ意味になります。ATOK のファイルは書き換えません。

- `uim-atok-tool` が `LD_PRELOAD` で ATOK の常駐プログラム（`atokx3auxd`）に読ませ、そこから起動する窓のプログラムに引き継がれます。
  `uim-atok-aux` から先は i386 のプログラムだけなので、amd64 のプログラムには渡りません。
- `'auto` は `uim-atok-tool` が見分ける。`jsgtkext.so` に `gtk_orientable_set_orientation` の名前があれば、対応モジュールが入っているとみなし、
  環境変数 `UIM_ATOK_GTKFIX_ORIENTATION=0` で崩れの直しを止めます。
- GTK+ 2.15 より前（`gtk_orientable_set_orientation` が無い）と、`jsgtkext.so` 以外からの `gtk_type_class()` では何もしません。
- 対応モジュールは公開元から入手できれば、入れておくのが本筋です。`install-system.sh --gtk216 パス` で入れられます。
  uim-atok はそのファイルを配布しません。`uim-atok-gtkfix.so` は、入れていない環境のためのものです。
- ATOK のほかの更新モジュールは、[ATOK X3 の更新モジュール](updates.md)にまとめました。

### 窓の大きさ（高解像度の画面）

ATOK はこの窓を、文字の大きさに関係なく幅 400、高さは最大 440 画素で作ります。文字は `Xft.dpi` に合わせて大きくなるので、
GNOME の表示の倍率と `xwayland-native-scaling` で 192 dpi になると、解説の下の方が隠れます。
`uim-atok-gtkfix.so` は、窓のプログラム（`BasicAux`）が渡すこの 2 つの数に dpi / 96 を掛け、画面からはみ出さないように置き直します。
解説では高さの上限をさらに 1.4 倍にし（今のフォントは行が高いため）、解説も同音語用例も、余った分は縮めます。
ATOK パレットやボタンは小さな絵（XPM）でできていて、窓の大きさも絵の大きさで決まるので、絵を読むときに同じ倍率で拡大します。
96 dpi 以下では何も変えません。`atok-gtk-fix` を `#f` にすると、これも止まります。

### 「次ページへ」のあとで窓が落ちる・乱れる

解説が窓に入りきらないとき、End（［End］:次ページへ）を押すと、ATOK は GtkScrolledWindow の `scroll_child` シグナルを引数 2 個で送ります。
GTK+ 2.24 のこのシグナルは戻り値（gboolean）を持ち、その置き場所も引数で受け取ります。ATOK は渡さないので、
スタックに残っていた値の指す所に 1 が書かれ、候補ウィンドウのデータが壊れて、少しあとで `BasicAux` が落ちていました
（ATOK の窓が消え、uim の候補ウィンドウが重なって出る）。`uim-atok-gtkfix.so` が置き場所を渡します。

候補に同音語用例と解説（電子辞典）の両方があるとき（右端の印が ≫）、ATOK は同音語用例を先に出します。これは ATOK の動作で、End で解説に切り替わります。
印が › の候補には片方しか無く、窓がもう出ていれば、次の候補でも同じ種類の表示が続きます。

### `Failed to load module` のメッセージ

GNOME は、すべての GTK+ のプログラムに追加のモジュール（音の `canberra-gtk-module`、アクセシビリティの `gail` と `atk-bridge`）を読むように知らせます
（XSETTINGS の `Gtk/Modules` か、環境変数 `GTK_MODULES`）。ATOK の窓は i386 の GTK+ 2 のプログラムなので、それらが無いと、
アプリケーションを起動した端末に `Failed to load module "canberra-gtk-module"` などと出ます。窓の動作には影響しません。
Debian 13 には GTK+ 2 用の `canberra-gtk-module` がもうありません。
`uim-atok-gtkfix.so` は、入っていないモジュールの名前だけをこの一覧から外します。入っているものは読まれます
（スクリーンリーダーを ATOK の窓で使うなら `libatk-adaptor:i386` を入れてください。試していません）。
パレットをドラッグしたときの `Can't confine to grabbed window` と、文字パレットの `attempt to allocate widget with width -5` も、
動作に影響しないので出ないようにしています。

## 仕組み

- uim：ブリッジが、カーソルが動いたと知るたびに `uim_set_cursor_location(uc, 基準, x, y, 幅, 高さ)`を呼ぶ。
  基準は、X11 では画面、Wayland では窓（`UCursorLocationOrigin_Screen`、`UCursorLocationOrigin_Window`）。
  入力メソッドは `register-im` のあとに `im-set-cursor-location-handler!` でハンドラを入れる（`register-im` の引数は変えていない）。
  ハンドラを持たない入力メソッドは呼ばれない。
- `atok.scm`：窓が基準のときは、GNOME Shell の拡張が書いた窓の位置を要求のたびに読んで、画面の位置に直す。
  PID が自分のものでなければ使わない。
- `atok.scm`：位置を覚えておき、次の要求に「` @ X Y 幅 高さ 種類`」として添える（helper はキーなどを ATOK に渡す前に位置を中継する）。
  ATOK 自身の候補ウィンドウが出ている間に位置が変わったときは、すぐに `spot` を送る。
- helper（direct 方式ではエンジン）：位置を `uim-atok-aux`（パレットのホスト）に中継し（`RELAY_SPOT`。中継の版 2）、
  以後そのコンテキストでは、ATOK の窓の描画命令を読み替えずに中継する（`'candidates` では同音語用例と解説だけ捨てる）。
  候補ウィンドウが出ているかは読み取って、応答の `(atokwin . #t)` で `atok.scm` に知らせる。
- `uim-atok-aux`：ATOK の補助オブジェクトに入力位置を尋ねられたら、カーソルの左下を返す（IIIMF の GTK+ のモジュールと同じ）。
  ATOK は描くたびに位置を尋ね、その点に候補ウィンドウの左上を置く（入りきらないときは上に回す）。
- 位置が 1 つ遅れる問題：GTK+ のアプリケーションは、キーの処理が済んでプリエディットが変わったあとで新しい位置を知らせる。
  ATOK はキーの処理の中で描くので、そのときに分かっているのは 1 つ前の位置になる（文節を移ると、前の文節の端に出ていた）。
  そこで `uim-atok-aux` は、ATOK の窓が出ている間に新しい位置が届いたら、その窓の最後の「表示」の命令を補助オブジェクトにもう一度渡し、
  位置を尋ね直させる。環境変数 `UIM_ATOK_AUX_NO_REPLAY` で止められる（比べるため）。

## 関連資料

[README](../README.md) ／ [ATOK パレットの操作と表示設定](palette.md) ／ [ATOK X3 の更新モジュール](updates.md) ／ [トラブルシュート](troubleshooting.md)
