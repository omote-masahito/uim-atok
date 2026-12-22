# ATOK X3 の更新モジュール

ジャストシステムは ATOK X3 for Linux の更新モジュールを公開していました（2008〜2011 年）。
ジャストシステムのホームページから入手してください。

| モジュール | 中身（確かめたもの） | uim-atok での扱い |
|---|---|---|
| アップデートモジュール（`atokx3up2.tar.gz`、2009-03-03 更新版） | ATOK の部分：`atokxup-20.0-3.0.0.i386.tar.gz`（ATOK 20.0.3.0。変換エンジン 2 個、パレットとプロパティとクリックパレットのプログラム、ヘルプ 2 ページ、サンプル 1 個）。IIIMF の部分：iiimd と IIIMF の GTK+ 入力モジュール（js3） | **ATOK の部分を入れる**。IIIMF の部分は入れない |
| GTK+ 2.16 対応モジュール（`atokx3gtk216.tar.gz`、2009 年） | `jsgtkext.so` 1 個 | `--gtk216` を指定したときだけ入れる（[解説と同音語用例の窓](windows.md)）。入れなくても `uim-atok-gtkfix.so` で直る |
| dpkg 1.15.8 対応 deb パッケージ（`atokx3dpkg1158_2.tar.gz`、2011-07-05 更新版） | IIIMF の deb 5 個（js3。新しい dpkg が受け付ける版番号に作り直したもの）と導入スクリプト。ATOK 本体の更新は無い | 要らない（uim-atok は dpkg を使わず tarball から入れる） |

アップデートモジュールの入れ方：

- メディアの tarball と同じディレクトリ（その下のディレクトリでもよい）に `atokx3up2.tar.gz` を置くか展開しておき、
  `install-system.sh` を実行します。ATOK X3 の tarball のあとに、ATOK の部分（`atokxup-20*.i386.tar.gz`）だけを展開します。
- メディアを CD のまま渡すときなど、同じ場所に置けないときは `--update パス` で指定します。
  パスは `atokx3up2.tar.gz`、その中の `atokxup-20*.i386.tar.gz`、それらのどちらかがあるディレクトリのどれでもかまいません。
  TARBALL_DIR を省くと、入っている ATOK X3 にアップデートモジュールだけを入れます。
- **同梱の導入スクリプト（`setupatok_up2.sh`、`_deb.sh`、`_tar.sh`）は使わないでください。**
  どれも iiimd を js3 に替えます。`_deb.sh` は dpkg に ATOK と IIIMF のパッケージが登録されていないと止まります（uim-atok は登録しません）。
- 元（20.0.1.0）に戻すには、メディアの tarball だけのディレクトリを渡して `install-system.sh` を実行し直します。

GTK+ 2.16 対応モジュールの入れ方：

- `install-system.sh --gtk216 パス` で入れます。パスは `atokx3gtk216.tar.gz` か、それがあるディレクトリです。指定したときだけ入れます。
  `--update` と一緒にも、TARBALL_DIR なし（入っている ATOK X3 に入れる）でも使えます。
- 入っていると、`atok-gtk-fix` の `'auto`（既定）は `uim-atok-gtkfix.so` の崩れの直しを使いません（窓の大きさの直しだけ使います）。
- 元に戻すには、メディアの tarball のディレクトリを渡して `install-system.sh` を実行し直します（メディアの `jsgtkext.so` に戻ります）。
- 確かめたこと（Xvfb）：単独で入れて、また TARBALL_DIR・`--update` と一緒に入れて、解説と同音語用例の窓が正しく出る（direct、iiimd）。崩れの直しは使われない。
  メディアだけで入れ直すと元の `jsgtkext.so` に戻る。中身の違う tarball（元の `jsgtkext.so` を詰めたもの、ATOK X3 本体の tarball）は止まる。
- 入れたあとは、アプリケーションとパレットの常駐プログラムを起動し直してください（direct 方式ではログインし直すのが確実です）。

js3 の iiimd について：「デスクトップにログインしているユーザーとは異なるユーザーで GTK+ アプリを起動できない現象」の回避として、
接続してきた相手の uid を確かめる処理を外したものです（モジュールに同梱のソースの差分 `permitotheruser.patch` のとおり。
iiimd のバイナリからも、その処理に使う `getsockopt` の呼び出しが無くなっています）。
uim-atok の iiimd 方式では、ほかのユーザーの学習データを読み書きできるようになるので使いません（[セキュリティ](security.md)）。

## 関連資料

[README](../README.md) ／ [製品メディアから手動で導入する](install.md) ／ [deb パッケージで導入する](deb.md) ／ [隔離の範囲とセキュリティ](security.md)
