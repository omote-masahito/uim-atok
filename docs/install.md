# 製品メディアから手動で導入する

## インストールの前提条件

deb で管理する場合は[パッケージの導入手順](deb.md)を参照してください。

- ATOK X3 のメディアにある tarball
  - `atokx-20_0-1_0_0_i386.tar.gz`
  - iiimd 方式を入れるなら `iiimf-{protocol-lib,client-lib,server}-trunk_r3104-js1.i386.tar.gz` と
    `iiimf-{protocol-lib,client-lib}-devel-trunk_r3104-js1.i386.tar.gz`（helper のビルドに必要）
  - iiimf-x / iiimf-gtk / properties / docs / notuse は不要です。
  - すでに入っているものは不要です（0.1.x で入れた ATOK X3 と IIIMF など）。
  - 任意：ジャストシステムの「ATOK X3 for Linux アップデートモジュール」（`atokx3up2.tar.gz`）。
    同じディレクトリに置けば、その ATOK の部分を入れます（[ATOK X3 の更新モジュール](updates.md)）。
- Debian 13 amd64 と uim（uim-gtk3、uim-qt5、uim-fep など、使っているブリッジ）
- 開発環境（コンパイラなど）は要りません。helper は、インストールのときに作る使い捨ての i386 環境の中でビルドします。
  そのあいだ、約 1 GB の一時領域と、i386 の基本システムのダウンロードが要ります。
  いまの環境でビルドすることもできます（`--build host`）。
- サンドボックスを完全に効かせるには Linux 6.7 以降（Debian 13 は 6.12）。

## インストール例

以下はオプション別の実行例です。
システム用のコマンドは必要なものを一つ選び、最後に各ユーザーが登録します。

```sh
# 1. システム全体（root）
sudo ./tools/install-system.sh /path/to/tarballs                   # direct 方式だけ（既定）
sudo ./tools/install-system.sh --backend both /path/to/tarballs    # 両方
sudo ./tools/install-system.sh --backend iiimd /path/to/tarballs   # iiimd 方式だけ
#    ATOK のプロパティや単語登録を開けるようにする（任意。下の 5 を参照。IIIMF の tarball も要る）
sudo ./tools/install-system.sh --aux /path/to/tarballs                       # direct 方式 + ATOK のウィンドウ
sudo ./tools/install-system.sh --backend both --aux /path/to/tarballs        # libpangox は Debian 11 のパッケージ
sudo ./tools/install-system.sh --backend both --aux --pangox build /path/to/tarballs  # libpangox はソースからビルド（場所は --build に従う）
#    helper をいまの環境でビルドする（gcc-multilib と make が入る。既定は使い捨ての i386 環境）
sudo ./tools/install-system.sh --backend both --build host /path/to/tarballs
#    ジャストシステムのアップデートモジュールを別の場所から（メディアの CD を渡すときなど。docs/updates.md）
sudo ./tools/install-system.sh --backend both --aux --update ~/Downloads/atokx3up2.tar.gz /media/cdrom
#    入っている ATOK X3 に、アップデートモジュールだけを入れる
sudo ./tools/install-system.sh --backend both --aux --update ~/Downloads/atokx3up2.tar.gz
#    GTK+ 2.16 対応モジュールも入れる（指定したときだけ入れる）
sudo ./tools/install-system.sh --backend both --aux --update ~/Downloads/atokx3up2.tar.gz --gtk216 ~/Downloads/atokx3gtk216.tar.gz /media/cdrom
#    必要なものがもう入っているなら、tarball のディレクトリは省けます
sudo ./tools/install-system.sh --backend both

# 2. iiimd 方式を入れたら、いったんログアウトしてログインし直す（グループ iiim を反映するため）

# 3. 各ユーザー：uim への登録
./tools/install-user.sh
# uim-pref-gtk3 などで「ATOK」を有効化・既定にして、再ログイン
```

tarball のディレクトリには、メディアの最上位のディレクトリ（`/media/cdrom` など。`ATOKX3/bin/tarball` を見る）も渡せます（0.6.0）。

値を取るオプション（`--backend`、`--build`、`--pangox`、`--update`、`--gtk216`）は、`--backend iiimd` とも `--backend=iiimd` とも書けます。
`--aux` は値を取りません（0.5.1 までの書き方 `--aux=build`、`--aux=binary`、`--aux-libs` も使えます）。

0.1.4 を使っている環境で両方式を使えるようにするには、`sudo ./tools/install-system.sh --backend both` と
`./tools/install-user.sh` を実行します。iiimd はそのまま動き続けます。

`install-system.sh` は、ATOK X3 と IIIMF のファイルを書き換えません。
0.3.2 までは `patchelf` で一部のファイルの依存ライブラリを外していました。
その環境は、tarball のディレクトリを付けて実行し直すと、元のファイルに戻ります。

## インストーラーの処理

1. tarball を調べる（ディレクトリを渡したとき）。
   メンバのパスに `..` があれば中止する。
   トップレベルのディレクトリを表示する。
   - 同じ名前の tarball がいくつかあれば、ファイル名の版がいちばん新しいものを使う（置いてあるディレクトリは見ない）。
   - iiimf-server は、中の iiimd が接続してきた相手を確かめるもの（メディアの js1）だけを使う。
     ジャストシステムの更新モジュールの iiimd（js3）は飛ばし、その旨を表示する（[ATOK X3 の更新モジュール](updates.md)）。
     そういうものが 1 つも無ければ中止する。
   - 更新モジュールの ATOK の部分（`atokxup-20*.i386.tar.gz`、または `atokx3up2.tar.gz` の中のもの）があれば、それも使う。
     `--update` で場所を指定したときは、TARBALL_DIR の中ではなくそこから取る（見つからなければ中止する）。
     `/opt/atokx3` の外のファイルがあれば中止する。
   - `--gtk216` を指定したときだけ、GTK+ 2.16 対応モジュール（`atokx3gtk216.tar.gz`）も使う。
     中身が `/opt/atokx3/lib/client/jsgtkext.so` だけでないとき、その `jsgtkext.so` が GTK+ 2.16 対応のもの
     （`gtk_orientable_set_orientation` を使うもの）でないときは中止する。ATOK X3 の tarball とアップデートモジュールのあとに展開する。
2. i386 のマルチアーチを有効にし、必要なものを入れる。
   どちらの方式でも libc6、libstdc++6、libgcc-s1 の各 `:i386` 版。
   ビルドのために、既定（`--build chroot`）では mmdebstrap と arch-test、`--build host` では gcc-multilib と make。
   iiimd 方式ではさらに libpam0g、libwrap0、libcrypt1、libxml2、zlib1g の各 `:i386` 版と locales。
   iiimd がリンクしている `libnsl.so.1` は libc6:i386 に入っています。
   gcc-multilib は `gcc-*-linux-gnu` 系のクロスコンパイラと同居できません（`--build host` のとき）。
   入れることで削除されるパッケージがあるときは、一覧を出して中止します。
   それでよければ `UIM_ATOK_ALLOW_REMOVE=1` を付けて実行してください。
3. tarball を `/` に展開する（`/var/run` は除外）。
   `/lib` のようなディレクトリへのシンボリックリンクは置き換えない（`--keep-directory-symlink`）。
   所有者は root にする（`--no-same-owner`）。
   展開したファイルの一覧は `/var/lib/uim-atok/manifest` に残る（前回までの一覧に足し合わせる）。
   setuid/setgid 付きで入ったファイルがあれば表示する。
   更新モジュールの ATOK の部分は、ATOK X3 の tarball のあとに展開する（同じファイルを上書きする）。
4. iiimd 方式のとき：
   - ja_JP.UTF-8 ロケールを生成する。
   - iiimd が要るライブラリがそろっているかを確かめる。足りなければ中止する。
   - ユーザーとグループ `iiim` と、iiimd のデータの置き場所 `/var/lib/iiim` を作り、
     `sudo` を実行したユーザーをグループ `iiim` に入れる。
     `iiimd-atok.service` を有効にして（再）起動する。systemd が動いていない環境では、ユニットを置くだけです。
     ほかにも使うユーザーがいるときは、`sudo usermod -aG iiim ユーザー名` で加えてください。
5. `--aux` を付けたとき：ATOK 自身のウィンドウ
   （プロパティ、単語登録、文字パレット。`/opt/atokx3/lib/client` の GUI プログラム）を開けるようにする。
   - `uim-atok-aux`（`/usr/local/libexec`）と `uim-atok-tool`（`/usr/local/bin`）を入れる。
     ATOK 自身の窓の崩れを直す `uim-atok-gtkfix.so`（`/usr/local/lib/uim-atok`、0.5.1。[ATOK 自身の窓](windows.md)）も入れる。
   - IIIMF のクライアントライブラリ（libiiimcf、libiiimp とヘッダ）を IIIMF の tarball から展開する。
     ATOK の GUI プログラムと `uim-atok-aux` がリンクしているためです。iiimd は、`--backend` で頼まないかぎり入れません。
   - GUI プログラムがリンクしているほかのライブラリを入れる。
   - GTK+ 2 と Pango の `:i386` 版（libgtk2.0-0t64、libpango-1.0-0、libpangoxft-1.0-0）。
     最小構成の Debian 13.7 では、依存を含めて 173 パッケージ、約 183 MB でした（すでに入っているものによって減ります）。
   - libpangox-1.0-0 の `:i386` 版。Debian は Debian 12 からこのパッケージを持っていないので、
     Debian 11 の最後の版（0.0.2-5.1）を使います。入れ方は 2 通りで、`--pangox` で選びます。
     - `--pangox binary`（既定）：Debian 11 の i386 パッケージをそのまま入れる。
       依存は libc6、libglib2.0-0、libpango-1.0-0、libx11-6 だけで、Debian 13 にそのまま入ります。
     - `--pangox build`：Debian 11 のソースパッケージから i386 向けにビルドして入れる。
       できたパッケージの版は `0.0.2-5.1+uimatok1` です。
       ビルドする場所は `--build` に従います（下の 6）。
       `--build host` のときは、ビルドの道具と i386 の -dev パッケージがこの環境に入ります
       （最小構成の Debian 13.7 で 145 パッケージ、約 386 MB）。
       amd64 の -dev パッケージだけ版が進んでいる環境（backports など）では、i386 版と同居できず入らないことがあります。
       そのときは既定の `--build chroot` を使ってください。
     - どちらも、ファイルは Debian のミラーから取ります（無くなっていれば snapshot.debian.org から）。
       チェックサムは Debian 11 の署名付きの索引にあるものと照合します。
     - `binary` は、libpangox がすでに入っていれば何もしません。
       `build` は、ここでビルドした版が入っていなければビルドして入れ替えます。
   - ビルドで `debian/rules` に足しているもの：
     `CFLAGS += -Wno-error=deprecated-declarations -Wno-error=int-conversion -Wno-error=implicit-function-declaration -Wno-error=incompatible-pointer-types`。
     今の Pango のヘッダには、このライブラリが呼ぶ関数のうち 2 つの宣言がありません（関数そのものは libpango に残っています）。
     GCC 14 ではこれがエラーになるので、警告に戻しています。
     宣言の無い関数は戻り値が `int` として扱われますが、i386 ではポインタと同じ幅なので害はありません。
     amd64 向けに同じことをすると、ポインタの上位 32 ビットが落ちます。
   - `--build host` のときは、i386 のクロスコンパイラ（crossbuild-essential-i386）が gcc-multilib と同居できないので、
     `CC="gcc -m32"` と `dpkg-buildpackage -a i386 -d` でビルドしています。
     `--build chroot` のときは、i386 の環境の中で素の `dpkg-buildpackage` を使います。
   - uim-atok はこれらのプログラムを起動しません。試してみるための指定です。
     プログラムは IIIMF のライブラリも要るので、`--backend iiimd` か `both` と一緒に使います。
6. helper をビルドし、`/usr/local/libexec/uim-atok-helper-direct`、`uim-atok-helper-iiimd` に置く。
   `--pangox build` のときは libpangox も一緒にビルドする。場所は `--build` で選びます。
   - `--build chroot`（既定）：mmdebstrap で使い捨ての i386 環境を作り、その中でビルドして、できたものだけを取り出す。
     環境は終わると消え、いまの環境にコンパイラは入りません。
     - i386 環境は、いまの環境と同じリリースを同じミラーから取って作ります（更新とセキュリティ更新を含む）。
       どこから取るかは、`/etc/apt` のファイルを読むのではなく、apt 自身に問い合わせます（`apt-get indextargets`）。
       作るのに使う行は実行時に表示します。
     - backports とディストリビューション以外の取得元は使いません。backports が設定されていれば、その旨を表示します。
       リリースのライブラリでビルドしたものは、より新しいライブラリでも動きますが、逆は保証されないためです。
     - iiimd 方式の helper は IIIMF のクライアントライブラリにリンクするので、
       展開済みの `/usr/include/iiim` と `/usr/lib/libiiimcf.so*`、`libiiimp.so*` を i386 環境に複写して使います。
     - ビルドは i386 環境の中のユーザー nobody で行います。
     - 最小構成の Debian 13.7 で、両方式と libpangox を合わせたインストール全体が 84 秒でした
       （回線が速い環境での値。大半は i386 環境のためのダウンロードです）。
     - マウントの権限が要ります。権限を絞ったコンテナの中などで失敗するときは `--build host` を使ってください。
   - `--build host`：いまの環境で `-m32` を付けてビルドする（0.3.4 までと同じ）。gcc-multilib と make が入ったままになります。
   0.2.0 までの名前 `/usr/local/libexec/uim-atok-helper` は、シンボリックリンクにして残します
   （direct があれば direct、無ければ iiimd）。`~/.uim` でこのパスを名指ししていても動き続けます。
7. 入っている `/usr/bin/iiimd` が更新モジュールのもの（js3）なら、警告を出す（どちらの方式でも）。
   メディアの tarball を付けて実行し直すと、メディアのものに戻ります。

## 関連資料

[README](../README.md) ／ [キー操作と ~/.uim の設定](settings.md) ／ [ATOK X3 の更新モジュール](updates.md) ／ [プロパティ、単語登録、文字パレット](aux.md)
