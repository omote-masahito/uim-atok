# トラブルシュート

まず helper 単体で変換を試します。
以下は手動インストール時の例です。
deb 版の helper は `/usr/local/libexec/` を `/usr/libexec/` に読み替えてください。

## 変換テストとログの確認

```sh
# 使用している方式のコマンドだけを実行する
test/helpertest.py --helper /usr/local/libexec/uim-atok-helper-direct -- "Zkanji ."
test/helpertest.py --helper /usr/local/libexec/uim-atok-helper-iiimd  -- "Zkanji ."
#  → ((uim-atok-helper . #t) (version . "0.9.0") (sandbox . full) (engine . direct) (aux-relay . #t) (spot . #t))
#     … 最後のほうに (commit "感じ") などが出れば ATOK まで通っている
#     （Z=ON、空白=変換、.=Enter。ほかの記号はファイル先頭の説明を参照）
./test/uimtest "Zkanji  ."            # libuim 経由の E2E（Z=全角/半角, .=Enter）

# direct 方式
cat "$XDG_RUNTIME_DIR/uim-atok/engine.log"                   # エンジンのログ
pgrep -u "$(id -u)" -fa 'uim-atok-helper-direct --engine'    # エンジンが動いているか
# 必要な場合のみ停止する
# pkill -u "$(id -u)" -f 'uim-atok-helper-direct --engine'     # エンジンを止める（辞書を閉じて終了する）

# iiimd 方式
systemctl status iiimd-atok           # iiimd が動いているか
ls -l /run/iiim/.iiimp-unix/9010      # ソケットがあるか（見えなければグループを確認）
id -nG | tr ' ' '\n' | grep -x iiim   # このセッションがグループ iiim に入っているか
```

## direct 方式で接続できない

- **`(error . "ATOK X3 is not installed …")` と返る。**
  `/usr/lib/iiim/le/atokx3/atokx3.so` がありません。
- **`(error . "cannot load the language engine …")` と返る。**
  `engine.log` に `dlopen() failed:` の行があります。
  i386 の libstdc++6 などが入っているか確かめてください。
- **`(error . "the ATOK user data … is in use by another engine …")` と返る。**
  別のランタイムディレクトリでエンジンが動いています。上の `pkill` で止めてください。
- **`--no-sandbox` を付けたときだけ通る。**
  エンジンが許可していないパスを、その環境のライブラリが必要としています。
  `--no-sandbox` のエンジンを `strace -f -e trace=file -p <pid>` で見て、
  使われているパスを `helper-direct/sandbox.c` の `read_only` に足してください。
  オプションを変えたら、動いているエンジンをいったん止めてください。
- **学習が効かない、スタイルがおかしい。**
  `"--trace-fop"` を付けてエンジンを起動し直すと、ATOK が触ったパスと結果がログに出ます。

## iiimd 方式で接続できない

- **`(error . "cannot connect to iiimd: permission denied …")` と返る。**
  グループ `iiim` に入っていないか、入れたあとログインし直していません。
- **`(error . "cannot connect to iiimd …")` と返る。**
  iiimd が動いていないか、`--server` の指定が違います。
  ライブラリが TCP に切り替えようとしても、サンドボックスが止めます。
- **`--no-sandbox` を付けたときだけ通る。**
  `strace -f -e trace=file` で EACCES になったパスを見て、
  `helper-iiimd/uim-atok-helper.c` の `sandbox_apply()` の `read_only` に足してください。
- **iiimd が起動しない。**
  `journalctl -u iiimd-atok` を見てください。
  ユニットの hardening の行を 1 つずつ外すと切り分けられます。

## 両方式の応答を比較する

どちらの方式の問題か分からないときは、もう一方の方式に切り替えて同じ操作をしてみてください。
両方で起きるなら、ATOK か atok.scm か uim のブリッジの側です。
`test/difftest.py` は、同じ要求列を 2 つの helper に流して応答を比べます（ファイル先頭の説明を参照）。

## ATOK 自身の候補窓が出ない

- アプリケーションが改造した uim のモジュールで動いているか：GTK+ 3 は `uim-cursor-run` から起動したか。
  xterm などは `/opt/uim-196/bin/uim-xim` が動いているか（`pgrep -fa uim-xim`）。
- `echo hello | /usr/local/libexec/uim-atok-helper-direct` の応答に `(spot . #t)` があるか。
- ATOK パレットが出ているか（パレットが出ていない入力欄では、ATOK は候補を uim に渡します）。
- `~/.uim` で `atok-native-windows?` を `#f` にしていないか。
- Wayland で動いているアプリケーションでは、GNOME Shell の拡張が要ります（[ATOK 自身の候補窓](windows.md)）。
  そのアプリケーションにフォーカスがある間に `cat "$XDG_RUNTIME_DIR/uim-atok/focus-window"` で 4 つの数が出るか、
  `gnome-extensions info uim-atok@omote-masahito.github.io` の状態が ACTIVE か。
  GNOME でなければ、GTK+ 3 なら `GDK_BACKEND=x11` で X にできます。

ATOK 自身の候補ウィンドウが画面の左上に出るとき（0.5.0）：0.4.5 以前の `uim-atok-aux` が動いています。
`pkill -f 'uim-atok-aux.*palette'` で止めてください（次にフォーカスを得たときに起動し直します）。

## 更新版の iiimd に関する警告

`install-system.sh` が「/usr/bin/iiimd is the iiimd of JustSystems' update modules」と警告したとき：
更新モジュールの導入スクリプトか、dpkg 1.15.8 対応 deb パッケージで iiimd が js3 に替わっています。
メディアの tarball のディレクトリを渡して `install-system.sh` を実行し直すと、メディアの iiimd に戻ります（[ATOK X3 の更新モジュール](updates.md)）。
dpkg に `iiimf-server` が登録されている場合は、その登録は残ったままです（`dpkg -l 'iiimf*'` で見られます）。

## 解説や同音語用例の文字が折り返される

- `uim-atok-tool --verbose palette` をそのディスプレイのシェルから実行し（先に上の `pkill` で常駐プログラムを止める）、
  `ATOK's windows get …uim-atok-gtkfix.so` が出るかを見る（公式の対応モジュールがあれば `jsgtkext.so is ATOK's update for GTK+ 2.16` も）。
- 常駐プログラムに渡っているか：`tr '\0' '\n' < /proc/$(pgrep -f jp.co.justsystem.atokx3.BasicAux | head -1)/environ | grep LD_PRELOAD`。
- `~/.uim` で `atok-gtk-fix` を `#f` にしていないか。`/usr/local/lib/uim-atok/uim-atok-gtkfix.so` があるか（`install-system.sh --aux` で入ります）。

## ATOK パレットが出ない

- `echo hello | /usr/local/libexec/uim-atok-helper-direct` の応答に `(aux-relay . #t)` があるか。
  無ければ上の `pkill` でエンジンを止めてください（次のキーで新しいエンジンが起動します）。
- 常駐プログラムがいるか：`ls "$XDG_RUNTIME_DIR"/uim-atok/aux-host-*` と `pgrep -fa 'uim-atok-aux.*palette'`。
- 常駐プログラムのメッセージを見る：そのディスプレイで `uim-atok-tool --verbose palette` をシェルから実行する
  （ほかのが動いていれば、すぐに終わります。先にそれを止めてください）。
  アプリケーションの環境に `UIM_ATOK_TOOL_VERBOSE=1` を入れておくと、`atok.scm` が起動したときのメッセージがアプリケーションの stderr に出ます。
- 中継を見る：direct 方式は `atok-helper-args` に `"--trace-aux"`（エンジンのログに出ます）。
  iiimd 方式は、アプリケーションの環境に `UIM_ATOK_TRACE_AUX=/tmp/ファイル名`（helper がそのファイルに書きます）。

## uim-atok を入れ直したのに、動作が変わらない

パレットの常駐プログラムもエンジンも、入れ直す前のものが動き続けます。入れ直したら、変換を確定してから両方を止めてください。

```sh
pkill -u "$(id -u)" -f 'uim-atok-aux.*palette'
pkill -u "$(id -u)" -f 'uim-atok-helper-direct --engine'
```

エンジンは次のキーで、パレットは次にアプリがフォーカスを得たときに、新しいものが起動します（同じアプリからのパレットの起動は 30 秒に 1 回まで）。
エンジンを止めると変換中の文字は失われます。
`atok.scm` を変えたときは、アプリも起動し直してください。

## テストプログラムのビルド

`test/uimtest.c` のビルド：`gcc -o test/uimtest test/uimtest.c $(pkg-config --cflags --libs uim)`

`test/gtkview.c` は、GTK3 の GtkTextView 1 個のウィンドウです。文字が入った時刻と、そのときウィンドウが前面だったかをファイルに書きます
（文字パレットの［確定］がその場で届くかを見るのに使いました）。
ビルド：`gcc -o gtkview test/gtkview.c $(pkg-config --cflags --libs gtk+-3.0)`、実行：`GTK_IM_MODULE=uim GTKVIEW_LOG=/tmp/view.log ./gtkview`

`test/wltest.c` は、GTK3 の GtkTextView か VTE（`USE_VTE=1`）にキーを流し込み、
候補窓の位置をスクリーンショットで確かめるためのものです。
撮影には `SHOT_CMD` で指定したコマンドを使います。

`test/desktop-test.sh` は、Claude Code の linux-use プラグインのデスクトップ（headless の labwc と Xwayland）に、
`test/gtkview.c` のウィンドウを Wayland と X11 で 1 つずつ開きます。
エンジン・設定・学習データは普段のものと別で、終了すると、起動したものをすべて止めます。
ビルドした helper を試すには `--helper helper-direct/uim-atok-helper-direct`、ほかのアプリを試すには `-- コマンド` を付けます。
labwc なので、`gnome-shell/` の拡張機能が必要な機能は確かめられません。

## 関連資料

[README](../README.md) ／ [既知の問題と制約](limitations.md) ／ [方式の切り替えと学習データの移行](migration.md) ／ [隔離の範囲とセキュリティ](security.md)
