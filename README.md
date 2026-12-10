# uim-atok: ATOK X3 for Linux (2007) を uim から使う

ATOK X3 for Linux の変換エンジン（i386、IIIMF Language Engine）を、
今の amd64 環境の uim から使うためのブリッジです。
（ATOK 自身のウィンドウの中で日本語を入力するときだけは、uim-xim を使います。「ATOK のプロパティと単語登録」）。

ATOK への届き方を 2 通り用意しています。
uim から見た helper のプロトコルは同じで、`~/.uim` の 1 行で切り替えられます。

```
uim (amd64, 各アプリ内)
  └─ atok.scm（Scheme のみ。ネイティブプラグインなし）
       │ パイプ：1 行リクエスト → 1 行の S 式応答
       │
       ├─ direct 方式 ─────────────────────────────────────────────
       │  uim-atok-helper-direct (i386、アプリごと。要求を中継するだけ)
       │       │ unix ソケット $XDG_RUNTIME_DIR/uim-atok/engine
       │  uim-atok-helper-direct --engine (i386、ユーザーごとに 1 個、Landlock で隔離)
       │    └─ /usr/lib/iiim/le/atokx3/atokx3.so を自プロセスにロード
       │
       └─ iiimd 方式 ──────────────────────────────────────────────
          uim-atok-helper-iiimd (i386、アプリごと。libiiimcf.so.3 にリンク、Landlock で隔離)
               │ IIIMP（unix ソケット /var/run/iiim/.iiimp-unix/9010）
          iiimd (i386、ユーザー iiim で常駐)
            └─ /usr/lib/iiim/le/atokx3/atokx3.so → /opt/atokx3/lib/server/*.so
```

## 2 つの方式

| | direct | iiimd |
|---|---|---|
| ATOK が動くプロセス | 自分のエンジン（ユーザー権限、ユーザーごとに 1 個） | iiimd（ユーザー iiim、システムに 1 個） |
| 常駐 | 無し（必要時に起動、最後のアプリが離れて 30 秒で終了） | systemd ユニット `iiimd-atok` |
| 必要な tarball | ATOK X3 だけ | ATOK X3 と IIIMF 5 個 |
| 追加のユーザー・グループ | 無し | `iiim`（使う人をグループに入れる） |
| 学習データ | `~/.local/share/uim-atok/<ユーザー名>/`（自分の所有） | `/var/lib/iiim/le/atokx3/users/<ユーザー名>/`（iiim の所有） |
| 2007 年のコードで動くもの | ATOK | ATOK、iiimd、IIIMF クライアントライブラリ |
| 隔離（Landlock） | エンジン。データディレクトリにだけ書ける | helper。iiimd 側はユニットの hardening |
| LE 切り替えホットキー（Ctrl+Shift+Space など） | ATOK に渡る | IIIMF クライアントが「ja (ATOK)」の候補を出す |
| OFF にしたときの ATOK のメッセージ（「読みが不適切です」など） | 消す | 候補窓に残る |

それ以外の応答は同じです。
**学習データは方式ごとに別の場所にあり、共有しません。**
方式を替えるときは `tools/migrate-userdata.sh` で複写してください。

direct 方式のエンジンは、iiimd が LE に対して果たしていた役割を自前で持ちます。
LE の出力（プリエディット、候補、確定文字列）を受け取り、LE のファイル操作を引き受けます。
iiimd の該当部分である IML ライブラリは、公開ソース（im-sdk 12.3.91）を同梱しています。
エンジンをユーザーごとに 1 個にしているのは、学習データを守るためです。
同じユーザーデータに対して ATOK を複数のプロセスで同時に動かすと、学習結果が失われることがあります
（3 プロセス同時の試験で 4 回中 3 回。呼び出しを排他しても 8 回中 6 回）。

## Canna LE での確認により判明したこと

ATOK の LE は非公開ですが、im-sdk には同じインターフェースで書かれた Canna の LE（`leif/canna/CannaLE.c`）があります。
これを i386 でビルドして両方式で動かすと、次の 2 つができます。

1. ソースを読んで、LE がふつうどう振る舞うか（IIIMF の約束事）を知る。ATOK がそこから外れている点が分かる。
2. ATOK と関係なく、direct 方式のエンジンが iiimd と同じ働きをするか確かめる。

分かったこと：

| 挙動 | Canna LE | ATOK X3 | このブリッジの扱い |
|---|---|---|---|
| トリガーキー（全角/半角） | 処理しない（未処理キーとして返す） | 処理しない（黙って捨てる） | IIIMF ではクライアントの仕事。direct 方式はエンジンが処理する |
| 変換モード OFF | 入力中の文字を捨てる。ステータス、候補、プリエディットを閉じる | 入力中の文字を捨てる。メッセージの候補は開いたまま | OFF の前に Enter を送って確定する。direct 方式は OFF で候補を閉じる |
| ResetSC | プリエディットを消し、入力中の文字列を返す | 何もしない（入力中の文字が残る） | reset のあと OFF → ON にして捨てさせる |
| 候補（LOOKUP） | START を送ってから DRAW | メッセージは START なしで DRAW することがある | START〜DONE の間だけ見せる（IIIMF クライアントと同じ） |
| プリエディット | START と DONE で開閉する | START は最初の 1 回。DONE は送らない | DONE は閉じるだけで、文字列は覚えておく |
| ステータス | 空文字列を描くことがある | START を送らない | 空は「ステータスなし」。DRAW で開く |
| プロセスの uid | デスクトップのユーザーに `setreuid` する。成功したかどうかで初期化の経路が変わる | `set*uid` は呼ばない（`getuid` と `getpwnam` は使う） | ― |
| stderr | 受け取ったキーコードをすべて出力する | 何も出力しない | direct 方式は LE のロード後、エンジンの stderr を捨てる |

Canna を動かして見つかり、直したもの（0.2.0 のエンジン）：

- プリエディットを DONE で閉じたあと同じ文字列で開き直すと、表示が空になった。
  IML ライブラリは「前回送った文字列との差分」を送り、同じなら何も送りません。
  0.2.0 は DONE で文字列を忘れていました。ATOK は DONE を送らないので、ATOK では表に出ません。
- 空のステータス文字列を `(status . "")` として返していた。iiimd 方式は返しません。

# インストール方法

（deb パッケージで入れるときは、下の「deb パッケージで入れる」を見てください。ATOK X3 のメディアと Debian 13 amd64 が要ります。）

- ATOK X3 のメディアにある tarball
  - `atokx-20_0-1_0_0_i386.tar.gz`
  - iiimd 方式を入れるなら `iiimf-{protocol-lib,client-lib,server}-trunk_r3104-js1.i386.tar.gz` と
    `iiimf-{protocol-lib,client-lib}-devel-trunk_r3104-js1.i386.tar.gz`（helper のビルドに必要）
  - iiimf-x / iiimf-gtk / properties / docs / notuse は不要です。
  - すでに入っているものは不要です（0.1.x で入れた ATOK X3 と IIIMF など）。
  - 任意：ジャストシステムの「ATOK X3 for Linux アップデートモジュール」（`atokx3up2.tar.gz`）。
    同じディレクトリに置けば、その ATOK の部分を入れます（下の「ATOK X3 の更新モジュール」）。
- Debian 13 amd64 と uim（uim-gtk3、uim-qt5、uim-fep など、使っているブリッジ）
- 開発環境（コンパイラなど）は要りません。helper は、インストールのときに作る使い捨ての i386 環境の中でビルドします。
  そのあいだ、約 1 GB の一時領域と、i386 の基本システムのダウンロードが要ります。
  いまの環境でビルドすることもできます（`--build host`）。
- サンドボックスを完全に効かせるには Linux 6.7 以降（Debian 13 は 6.12）。

## deb パッケージで入れる場合

Debian 13 amd64 向けの deb パッケージです。このソースから作る uim-atok のパッケージ 5 個と、
利用者のメディアからその場で作る ATOK X3 のパッケージ 4 個に分かれます。
uim-atok のパッケージは配布していないため、下の「ATOK X3 なしでのビルド」の手順で作ってください
（amd64 の Debian 13 なら、i386 の環境を用意せずに作れます）。

| パッケージ | アーキテクチャ | 中身 | 出どころ |
|---|---|---|---|
| `uim-atok` | all | `atok.scm`（`/usr/share/uim`）、`uim-atok-tool`、`migrate-userdata.sh`。uim への登録 | ソースから作る |
| `uim-atok-direct` | i386 | direct 方式の helper（`/usr/libexec`） | ソースから作る |
| `uim-atok-iiimd` | i386 | iiimd 方式の helper、`iiimd-atok.service`、ユーザーとグループ `iiim` | ソースから作る |
| `uim-atok-aux` | i386 | `uim-atok-aux`（`/usr/libexec`）、`uim-atok-gtkfix.so`（`/usr/lib/uim-atok`） | ソースから作る |
| `atokx3-installer` | all | `atokx3-install`（ATOK X3 のパッケージを作って入れるコマンド） | ソースから作る |
| `atokx3` | i386 | ATOK X3 の変換エンジン、辞書、設定（`/opt/atokx3`、`/etc/opt/atokx3`、`/usr/lib/iiim/le/atokx3`） | メディアから作る |
| `atokx3-gui` | i386 | ATOK 自身の窓（`/opt/atokx3/lib/client`）とヘルプ（`/opt/atokx3/doc`） | メディアから作る |
| `atokx3-iiimf-client` | i386 | メディアの `libiiimcf.so.3`、`libiiimp.so.1` | メディアから作る |
| `atokx3-iiimf-server` | i386 | メディアの iiimd（js1） | メディアから作る |

```sh
# 1. atokx3-installer を入れ、メディアから ATOK X3 のパッケージを作って入れる
sudo apt install ./atokx3-installer_0.9.0-1_all.deb
sudo atokx3-install /media/cdrom
#    アップデートモジュール（と GTK+ 2.16 対応モジュール）も入れるなら
sudo atokx3-install --update ~/Downloads/atokx3up2.tar.gz /media/cdrom
sudo atokx3-install --update ~/Downloads/atokx3up2.tar.gz --gtk216 ~/Downloads/atokx3gtk216.tar.gz /media/cdrom

# 2. uim-atok のパッケージ（direct 方式。iiimd 方式なら uim-atok-iiimd、ATOK 自身の窓も使うなら uim-atok-aux を足す）
sudo apt install ./uim-atok_0.9.0-1_all.deb ./uim-atok-direct_0.9.0-1_i386.deb
sudo apt install ./uim-atok-iiimd_0.9.0-1_i386.deb ./uim-atok-aux_0.9.0-1_i386.deb   # 任意

# 3. iiimd 方式を使う人はグループ iiim に入れて、ログインし直す
sudo adduser ユーザー名 iiim

# 4. uim-pref-gtk3 などで「ATOK」を有効化・既定にして、再ログイン（install-user.sh は要りません）
```

先に uim-atok のパッケージを入れてしまった場合（全部を `dpkg -i` に渡したときなど）、`atokx3` などが無いので、uim-atok のパッケージは
「依存関係の問題」で設定が見送られます。そのあと `sudo atokx3-install /media/cdrom` を実行すると、ATOK X3 のパッケージを入れて、
待っていたパッケージもすべて設定します（`apt-get --fix-broken install` と同じことを、ローカルのリポジトリができてから行います）。

`atokx3-installer` を入れたとき（postinst）に ATOK X3 まで入れることはしません。
パッケージを入れている間は dpkg がロックを持っているので、postinst から別のパッケージを apt や dpkg で入れることができず
（Debian のポリシーでも禁じられています）、メディアの場所も分からないためです。
postinst は、ATOK X3 がまだ入っていなければ、次に `atokx3-install` を実行するよう表示します。

`atokx3-install` が行うこと：

1. メディア（最上位のディレクトリ。`ATOKX3/bin/tarball` を見る）か、tarball を置いたディレクトリから、
   ATOK X3 と IIIMF（protocol-lib、client-lib、server）の i386 の tarball を探す。
   選び方と調べ方は `install-system.sh` と同じです（同じ `tools/atokx3-media.sh` を使います）。
   iiimf-server は接続してきた相手を確かめるもの（メディアの js1）だけを使い、
   更新モジュールは ATOK の部分だけを使います（下の「ATOK X3 の更新モジュール」）。
   ATOK X3 の tarball に `/opt/atokx3`、`/etc/opt/atokx3`、`/usr/lib/iiim` 以外のファイルがあれば中止します。
2. tarball を作業用のディレクトリに展開し（更新モジュール、GTK+ 2.16 対応モジュールの順に上書き）、
   上の 4 個のパッケージを `dpkg-deb` で作る。ファイルは tarball のまま（書き換えない）で、所有者だけ root にします。
   `/etc` の下のファイルは conffile です。版は ATOK が `20.0.1.0.0-1`（更新モジュールを入れると `20.0.3.0.0-1`、
   GTK+ 2.16 対応モジュールも入れると `+gtk216` が付く）、IIIMF が `3104-js1` です。
   依存関係は、Debian 13 で `dpkg-shlibdeps` が出したものを書いてあります（64 ビット time_t 移行前の名前を代わりに許す）。
3. Debian 11 の `libpangox-1.0-0`（i386）を取り、SHA-256 を確かめる（`install-system.sh --aux` と同じもの）。
4. 5 個のパッケージをローカルの apt リポジトリ `/var/lib/atokx3-installer/repo` に置き、
   `/etc/apt/sources.list.d/atokx3-installer.sources` に登録する（`apt-ftparchive` で索引を作る。`Trusted: yes`）。
   uim-atok のパッケージを入れるとき、apt が依存（`atokx3-gui` など）をここから取ります。
5. i386 のマルチアーチが無ければ足して `apt-get update` し、`atokx3` を入れる。
   ほかの 4 個のうちすでに入っているものも、作った版に入れ替えます（版をそろえるため）。`--all` なら 4 個とも入れます。
   入れることで削除されるパッケージがあるときは中止します（`ATOKX3_ALLOW_REMOVE=1` で続ける）。
   入っている `atokx3` のほうが新しい（前回は `--update` や `--gtk216` を付けた）ときは中止します。古い版に戻すなら `--downgrade` を付けます。

- `--build-only [--output ディレクトリ]`：パッケージを作るだけで、何も入れず、システムも変えません。root も要りません。
- `--remove-repository`：ローカルのリポジトリと apt の登録を消します（入れたパッケージは残ります）。
  `atokx3-installer` を purge しても消えます。
- 作ったパッケージには ATOK X3 が入っています。そのコンピューターで使うためのもので、ほかの人に渡すことはできません。

パッケージの作りについて：

- helper と `uim-atok-aux` は i386 のパッケージで、`Multi-Arch: foreign` です。amd64 の Debian に i386 のまま入り、
  `uim-atok`（all）の依存を満たします。
- パッケージの中のパスは `/usr`（`/usr/libexec`、`/usr/bin`、`/usr/lib/uim-atok`、`/usr/share/uim`）です。
  `install-system.sh` が入れる `/usr/local` のものとは別です。
- `uim-atok-iiimd` は、ユーザーとグループ `iiim` と `/var/lib/iiim` を作り、`iiimd-atok.service` を有効にして起動します。
  ja_JP.UTF-8 ロケールが無ければ、その旨を表示します（`dpkg-reconfigure locales` で足す。依存にはしていません。
  i386 のパッケージから `locales` に依存すると、apt が `locales-all` を選ぶためです）。
  パッケージを purge しても、ユーザー `iiim` と学習データ（`/var/lib/iiim`）は消しません。
- ビルドは、i386 の Debian 13 の中での `dpkg-buildpackage -b` か、amd64 の Debian 13 からのクロスビルド
  `dpkg-buildpackage -a i386` です（`debian/`。下の「ATOK X3 なしでのビルド」）。
  IIIMF のヘッダとライブラリは、ビルドのときに Debian の im-sdk 12.3.91 を取って使います。ネットワークが要ります。
- GitHub Actions（`.github/workflows/build.yml`）は、`i386/debian:trixie` のコンテナでパッケージが作れることと
  lintian の結果を確かめます。できたパッケージは成果物にもリリースにも置きません。

### install-system.sh から deb パッケージへ

`install-system.sh` で入れた環境では、次の順に入れ替えます。

```sh
# 1. ATOK X3 のパッケージを作って入れる（/opt/atokx3 などは、パッケージのファイルに置き換わる）
sudo apt install ./atokx3-installer_0.9.0-1_all.deb
sudo atokx3-install --update ~/Downloads/atokx3up2.tar.gz /media/cdrom
# 2. /usr/local に入れたものと、iiimd 方式のユニットを外す
sudo rm -f /usr/local/libexec/uim-atok-helper* /usr/local/libexec/uim-atok-aux /usr/local/bin/uim-atok-tool
sudo rm -rf /usr/local/lib/uim-atok /usr/local/share/uim-atok /usr/local/share/doc/uim-atok
sudo systemctl disable --now iiimd-atok; sudo rm -f /etc/systemd/system/iiimd-atok.service; sudo systemctl daemon-reload
# 3. 各ユーザー：install-user.sh での登録を外す（残すと、そちらの atok.scm が使われ続ける）
uim-module-manager --unregister atok --path ~/.uim.d/plugin; rm -f ~/.uim.d/plugin/atok.scm
# 4. uim-atok のパッケージを入れる
sudo apt install ./uim-atok_0.9.0-1_all.deb ./uim-atok-direct_0.9.0-1_i386.deb ./uim-atok-iiimd_0.9.0-1_i386.deb ./uim-atok-aux_0.9.0-1_i386.deb
```

- `atokx3-install` は、`install-system.sh` が残した `/var/lib/uim-atok/manifest` を `manifest.before-packages` に改名します。
  下の「アンインストール」の `manifest` の行で、パッケージのファイルを消してしまわないためです。
- 学習データはそのまま使えます（direct 方式は `~/.local/share/uim-atok`、iiimd 方式は `/var/lib/iiim`）。
- ATOK X3 をパッケージで入れたあとは、`install-system.sh` に tarball（`TARBALL_DIR`、`--update`、`--gtk216`）を渡すと中止します。
  パッケージのファイルを上書きしてしまうためです。

## インストール（install-system.sh）

deb パッケージを使わずににインストールします。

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
#    ジャストシステムのアップデートモジュールを別の場所から（メディアの CD を渡すときなど。下の「ATOK X3 の更新モジュール」）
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

`install-system.sh` が行うこと：

1. tarball を調べる（ディレクトリを渡したとき）。
   メンバのパスに `..` があれば中止する。
   トップレベルのディレクトリを表示する。
   - 同じ名前の tarball がいくつかあれば、ファイル名の版がいちばん新しいものを使う（置いてあるディレクトリは見ない）。
   - iiimf-server は、中の iiimd が接続してきた相手を確かめるもの（メディアの js1）だけを使う。
     ジャストシステムの更新モジュールの iiimd（js3）は飛ばし、その旨を表示する（下の「ATOK X3 の更新モジュール」）。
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
     ATOK 自身の窓の崩れを直す `uim-atok-gtkfix.so`（`/usr/local/lib/uim-atok`、0.5.1。「ATOK 自身の窓」）も入れる。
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

## 方式の切り替え

`~/.uim` に書きます。アプリを起動し直すと反映されます。

```scheme
(define atok-backend 'direct)   ; または 'iiimd
```

書かなければ、direct の helper が入っていれば direct、無ければ iiimd です。

学習データを持っていくには：

```sh
# iiimd → direct
sudo systemctl stop iiimd-atok
./tools/migrate-userdata.sh to-direct
sudo systemctl start iiimd-atok           # iiimd 方式も使い続けるなら

# direct → iiimd
sudo systemctl stop iiimd-atok
./tools/migrate-userdata.sh to-iiimd
sudo systemctl start iiimd-atok
```

- 複写元は消しません。複写先にデータがあるときは中止します。
  `--replace` を付けると、複写先を `….before-migration.日時` に退避してから複写します。
- iiimd のディレクトリは iiim 所有の 0700 なので、sudo を使います。
- iiimd が動いている間と、direct 方式のエンジンが動いている間は実行しません
  （エンジンは、ATOK を使うアプリをすべて閉じて 30 秒で終了します）。
- 2 つの方式を行き来して使うと、学習はそれぞれに貯まります。合流はできません。

## 使い方と設定

- ON/OFF は uim の `generic-on-key` / `generic-off-key` です（既定は全角/半角、Shift+Space）。
  ON の間のキーはすべて ATOK に送ります。
  変換キー、確定、文節操作は ATOK 自身のキー設定（既定は ATOK スタイル）に従います。
  ATOK が処理しなかったキーはアプリに渡ります。
- IIIMF のトリガーキー（全角/半角、Alt+全角/半角、Ctrl+Space）は、どちらの方式でも ON/OFF として働きます。
- `~/.uim` で上書きできる変数：
  ```scheme
  (define atok-backend 'direct)
  (define atok-helper-args '())
  (define atok-show-status-in-toolbar? #t)
  (define atok-helper-command "…")   ; 別の場所の helper を使うときだけ
  (define atok-tool-keys? #t)             ; Ctrl+F12 などで ATOK のウィンドウを開く
  (define atok-tool-commit-at-once 'gtk)  ; 文字パレットの文字をいつ入れるか
  (define atok-palette? #t)               ; ATOK パレット（ツールバー）を出す
  (define atok-native-windows? #t)        ; ATOK 自身の窓を入力位置に（改造した uim のとき）
  (define atok-gtk-fix 'auto)             ; ATOK 自身の窓の GTK+ 2.15 以降での崩れを直す
  (define atok-palette-window? #t)        ; パレットの窓を出す（#f は ATOK 20.0.3.0 のとき）
  (define atok-status-window? #f)         ; 入力位置に ATOK の状態の窓を出す（ATOK 20.0.3.0 のとき）
  ```
  あとの 7 つは下の「ATOK のプロパティと単語登録」「ATOK パレット」「ATOK 自身の窓」で説明します。
- `atok-helper-args` に入れられるオプション。相手の方式のオプションは無視されます。
  - 両方：
    - `"--no-sandbox"`：サンドボックスを使わない（切り分け用）。
    - `"--require-sandbox"`：サンドボックスが完全に効かないカーネルでは ATOK につながない。
  - direct（helper が、自分の起動するエンジンに渡します。すでに動いているエンジンには効きません）：
    - `"--data-dir" "/path"`：学習データの置き場所。
    - `"--idle" "秒"`：最後のアプリが離れてからエンジンが終了するまでの時間（既定 30）。
    - `"--trace-fop"`：ATOK のファイル操作をログに出す（パスだけ）。
  - iiimd：
    - `"--server" "/var/run/iiim/.iiimp-unix"`：iiimd の unix ソケットがあるディレクトリ。
      ソケットそのもの（`…/.iiimp-unix/9010`）を書いても同じです。
      省略するとクライアントライブラリが自分で探し、同じ場所に行き着きます。
    - `"--allow-tcp"`：クライアントライブラリに TCP を使わせる。
- direct 方式のソケットとログは `$XDG_RUNTIME_DIR/uim-atok/` にあります（`engine`、`engine.log`、`engine.log.old`）。
  `XDG_RUNTIME_DIR` が無いときは `/tmp/uim-atok-<uid>/` です。
  ログに入るのは起動、終了、エラーだけです。
  LE が stderr に出すものは、LE のロードが済んだあとは捨てています。
- direct 方式で、ATOK は学習データを `/var/lib/iiim/le/atokx3/users/<ユーザー名>/` に置いているつもりで動いています。
  エンジンがファイル操作の入口でパスを付け替えています。

## ATOK のプロパティと単語登録

`install-system.sh --aux` で入れると、ATOK 自身のウィンドウを開けます。

```sh
uim-atok-tool property      # ATOK プロパティ（環境設定）
uim-atok-tool regword       # 単語登録
uim-atok-tool charpalette   # 文字パレット
```

- ATOK が ON で、入力中の文字がないときは、ATOK のキーでも開きます：Ctrl+F12（プロパティ）、Ctrl+F7（単語登録）、
  Ctrl+F11（文字パレット）。`~/.uim` に `(define atok-tool-keys? #f)` と書くと、これらのキーは 0.3.6 までと同じく
  ATOK にそのまま渡ります（ATOK が受け取るだけで、ATOK パレットが出ていなければ何も開きません）。
  ATOK パレットが出ているときは、これらのキーはいつも ATOK に渡り、ATOK 自身がパレットの常駐プログラムを通してウィンドウを開きます
  （次の節「ATOK パレット」）。
- uim のツールバーには「ATOK」のメニューが増え、そこからも開けます。
- 開くのは、uim-atok が使っている ATOK そのもののウィンドウです。設定の変更や登録した単語は、その場で入力に反映されます。
  どちらの方式でも、プロパティで句点を変えて OK を押すと次の入力から変わること、登録した単語が変換の候補に出ることを確かめました。
- コマンドはウィンドウを閉じると終わります。開いている間にもう一度実行すると、動いているほうが次のウィンドウを開きます。
- ウィンドウは 2007 年の X11 プログラム（GTK+ 2、i386）です。Wayland では Xwayland が要ります（`DISPLAY` が設定されていること）。
  Xwayland の上での動作は確かめていません。確かめたのは Xvfb とウィンドウマネージャ（openbox）の上です。
- **ウィンドウの中で日本語を入力するには uim-xim が要ります。**
  これらのプログラムは GTK+ 2 の i386 版で、使える入力方式は XIM だけです。
  `uim-atok-tool` は `GTK_IM_MODULE=xim` と、`XMODIFIERS` が空なら `@im=uim` を設定して起動します。
  uim-xim が動いていれば uim が、つまり ATOK 自身が入力を受け持ちます
  （direct 方式で、単語登録の欄に ATOK で入力して変換するところまで確かめました）。
  uim-xim が動いていなければ、英数字しか入力できません。
- **文字パレットで［確定］した文字は、パレットを開いたアプリケーションに入ります。**
  - uim を GTK+ の入力モジュールとして使っているアプリケーション（gedit など）には、［確定］を押したその場で入ります。
    アプリケーションのウィンドウに切り替える必要はありません。
  - それ以外（uim-xim を通す XIM のアプリケーション、Qt のアプリケーション）には、
    そのアプリケーションにフォーカスが戻ったときか、次にキーを打ったときに入ります。
    続けて［確定］した文字はまとめて入ります。
    その場で入れないのは、これらではフォーカスのないウィンドウに文字を渡しても届かない（Qt は、届かないと考えられる）からです。
    uim-xim では xterm で試して（uim 1.8.8）、文字が届かず、そのあと打った文字も入らなくなりました。
    Qt は試していません。uim の Qt 5 用モジュールのソースでは、確定文字列の渡し先がアプリケーションの「フォーカスのあるオブジェクト」で、
    ウィンドウが前面にないときは渡し先がありません。
  - `~/.uim` の `atok-tool-commit-at-once` で変えられます：`'gtk`（既定。上のとおり）、`#t`（どのアプリケーションでもその場で入れる）、
    `#f`（その場では入れない。0.4.1 と同じ）。
  - 文字が入るのは、パレットを開いたアプリケーションの、開いたときの入力欄です。
    パレットを開いたあとでほかのアプリケーションを使っていても、そちらには入りません。
  - `uim-atok-tool charpalette` をシェルから起動したときは、開いたアプリケーションがありません。
    前に ATOK のウィンドウをキーやツールバーから開いたアプリケーションがあればそこに、
    なければ、次にフォーカスを得たかキーを打ったアプリケーション（uim-atok を使っているもの）に入ります。
    パレットを開いたアプリケーションを先に閉じたときも同じです。
  - 1 分たっても行き先がなければ捨てます。
- ATOK パレットを出さない設定（`atok-palette?` が `#f`）では、ウィンドウを開いている間だけ、画面の隅に ATOK パレットも出ます。
  そのときパレットが示すのは `uim-atok-tool` 自身の入力コンテキストの状態で、アプリケーションでの入力の状態ではありません。
  0.4.3 からは、ATOK を使う入力欄にフォーカスがある間、その入力欄のパレットが出ます（次の節）。

仕組み：

- IIIMF では、言語エンジンは自分ではウィンドウを出さず、クライアントに「この補助オブジェクトを開始せよ」と伝えます。
  クライアントは、エンジンが配る共有ライブラリ（X 補助オブジェクト。ATOK X3 では `/usr/lib/iiim/le/atokx3/atokx3aux.so`）を
  読み込んでその指示を渡し、オブジェクトからの値をエンジンに返します。2007 年にこれをしていたのは IIIMF の XIM サーバと GTK+ 2 用モジュールでした。
- `uim-atok-aux` は、この役だけをする小さな IIIMF クライアントです。入力コンテキストを 1 つ作り、補助オブジェクトを読み込み、
  ウィンドウを開くための ATOK のキー（Ctrl+F12 など）をそのコンテキストに送ります。アプリケーションで入力した文字は通りません。
  クライアントと補助オブジェクトの間のインターフェースは im-sdk のもの（`iiimpAux.h`。Canna LE の補助オブジェクトも同じもの）です。
- 補助オブジェクトが起動する ATOK のプログラム（常駐プログラムと各ウィンドウ）は、それぞれが自分で IIIMF のサーバに接続します
  （環境変数 `IIIM_SERVER` の示す先）。
  - iiimd 方式では、その相手は iiimd です。
  - direct 方式には iiimd がないので、エンジンが 2 つめのソケット（`$XDG_RUNTIME_DIR/uim-atok/iiimp`）で
    IIIMP（iiimd のプロトコル）の一部を話します。扱うのは、接続、入力コンテキストの作成と破棄、フォーカス、変換モード、
    キーイベント、補助オブジェクトの開始・描画・終了と値の受け渡しだけです。プリエディットや候補は送りません
    （このソケットから文字入力はできません）。接続できるのは同じユーザーのプロセスだけです。
- 文字パレットの文字は、パレットから補助オブジェクトを経てエンジンに渡り、エンジンが `uim-atok-aux` のコンテキストに確定します
  （アプリケーションのコンテキストにではありません）。これをアプリケーションに届けるために：
  - `atok.scm` は `uim-atok-tool` を起動する前に、helper に「このコンテキストから ATOK のウィンドウを開く」と伝えます（`auxowner`）。
    確定された文字はこのコンテキストのものとして預かり、ほかのコンテキストには渡しません。
  - direct 方式では、エンジンが IIIMP 側のコンテキストへの確定を預かります。
    同時に、IIIMP の決まりどおり `uim-atok-aux` にも確定を送ります（`uim-atok-aux` が確定を知るためで、文字は使いません）。
  - iiimd 方式では、`uim-atok-aux` が `$XDG_RUNTIME_DIR/uim-atok/aux-commit` に書き、helper が取り出します。
    どのコンテキストのものかは、同じ場所の `aux-owner` に helper が書いておきます
    （helper はこれらのファイルをサンドボックスに入る前に開いておきます。サンドボックスの範囲は変えていません）。
  - 預かった文字は、そのコンテキストからの `poll`、`focus`、`key` のどれかの応答に載ります。
  - その場で入れるために、`uim-atok-aux` は確定を知ると uim-helper-server（uim のツールバーや設定ツールが使っている、
    uim のプロセス間の連絡役）に 1 行のメッセージを送ります。内容は「`atok.scm` の変数 `atok-aux-commit-signal` の値が変わった」（`prop_update_custom`）で、
    文字そのものは入っていません。uim-helper-server のメッセージの多くは、フォーカスのあるアプリケーションだけが処理します。
    このとき前面にあるのは ATOK のウィンドウなので、フォーカスに関係なくすべての uim のプロセスが処理するこのメッセージを使っています。
    受け取った `atok.scm` は、自分のプロセスから ATOK のウィンドウを開いていて、`atok-tool-commit-at-once` が許す場合に、
    helper に `poll` を送って文字を受け取り、確定します。
    メッセージが届かなかったとき（uim-helper-server が動いていないなど）は、文字は預かったままで、次の `focus` か `key` で入ります。
    二重に入ることはありません。
  - GTK+ の入力モジュールかどうかは、`atok.scm` が自分のプロセスの `/proc/self/maps` に入力モジュールのファイル
    （`…/immodules/im-uim.so`。GTK+ 2 と 3）があるかで見分けています。uim は入力方式に、どのブリッジの中で動いているかを教えないためです。
  - `uim-atok-aux` は 32 ビットのプログラムで libuim を使えないので、uim-helper-server へのメッセージは自分で書いています
    （ソケットは `$XDG_RUNTIME_DIR/uim/socket/uim-helper`、なければ `~/.uim.d/socket/uim-helper`。相手が同じユーザーのプロセスであることを確かめます）。
  - `uim-atok-aux` はアプリケーションのウィンドウの代わりに、見えない（InputOnly の）X のウィンドウを 1 個、画面の左上隅に 1 ドットの大きさで出しています。
    これが出ていないと、［確定］が ATOK の常駐プログラムのところで止まりました。
- `uim-atok-aux` は、ウィンドウが閉じられたのを X のウィンドウの状態で知ります（エンジンからは通知が来ません）。
  終わるときに、補助オブジェクトが起動したプログラムを止めます。放っておくと、それらは X のセッションが終わるまで残り、
  パレットが画面に出たままになるためです。

- 両方式：`uim-atok-tool property` でプロパティが開く。句点を「．」にして OK → 別の helper からの入力が「あ．」になる。
- 両方式：`uim-atok-tool regword` で単語登録が開く。単語と読みを入れて OK → その読みの変換結果が登録した単語になる。
- direct 方式：エンジンを起動し直したあとも、上の設定と単語が残っている。
- libuim 経由（`test/uimtest` の `O`、`W`）：direct 方式で Ctrl+F12、iiimd 方式で Ctrl+F7 を押すとウィンドウが開く。閉じるとプロセスは残らない。
- 両方式：文字パレットで文字を選んで［確定］→ 別の helper の次の `focus` の応答に `(commit "A")`（iiimd 方式では半角カナでも確認）。
  2 回［確定］すると `(commit "AA")`、その次の `focus` には何も載らない（direct 方式）。
  libuim 経由（`test/uimtest` の `L`、`F`）でも、Ctrl+F11 で開いて［確定］し、フォーカスを戻すと確定文字列が届く（両方式）。
- direct 方式：0.3.6 の helper との応答の比較（1,227 個）で相違なし。
- direct 方式の IIIMP：壊れたメッセージ 4,500 個（`test/iiimp-fuzz.py`、種 1〜3）を ASan / UBSan 付きのエンジンに送って報告なし。
  そのあとも正しい要求に答える。ASan / UBSan 付きのエンジンでプロパティを開いて閉じる操作でも報告なし。

- 両方式：Ctrl+F11 でパレットを開き、文字を選んで［確定］→ パレットが前面のまま、アプリケーションに文字が入る。
  続けてもう 1 文字［確定］しても同じ。アプリケーションに戻っても、二重には入らない。そのあとの入力も普通にできる。
- 両方式：uim-xim が動いていて、パレットの［コード］欄をクリックしてから（この欄が uim-xim のフォーカスを得る）［確定］しても、
  アプリケーションに入る。［コード］欄には入らない。
- 両方式：アプリケーションを 2 つ動かし、A からパレットを開いたあと B で入力してから［確定］→ A に入る。B には入らない。
  A を閉じてから［確定］→ B に戻ったときに B に入る。
- 両方式：uim のツールバーがメニューから送るのと同じメッセージ（`prop_activate`）でパレットを開いて［確定］→ その場で入る。
  ツールバーそのものでは試していません。
- 両方式：`uim-atok-tool charpalette` をシェルから起動して［確定］→ アプリケーションに戻ったときに入る。
  アプリケーションからキーで開いて閉じたあとにシェルから起動した場合は、そのアプリケーションにその場で入る。
- direct 方式：`(define atok-tool-commit-at-once #f)` では、アプリケーションに戻ったときに 2 文字まとめて入る。
- 両方式：xterm（uim-xim 経由）から開いて 2 回［確定］→ xterm に戻ったときに 2 文字とも入り、そのあとの入力も普通にできる。
- 両方式：libuim 経由（`test/uimtest`。uim-helper-server を使わない）では、0.4.1 と同じくフォーカスを戻したときに届く。
- direct 方式：0.4.1 のエンジンが動いたままのところに 0.4.2 の `atok.scm` と `uim-atok-aux` を使う → エラーは出ず、0.4.1 と同じく戻ったときに入る。
- direct 方式：0.3.6 の helper との応答の比較（1,227 個）で相違なし。
  壊れた IIIMP メッセージ 6,000 個（種 1〜4）を ASan / UBSan 付きのエンジンに送って報告なし。
  上の 2 番目と 3 番目の操作を、ASan / UBSan 付きのエンジン（direct 方式）と helper（iiimd 方式）で行って報告なし。
- Debian 13.7 のユーザーランド（chroot。uim 1.9.6。`install-system.sh --backend both --aux` を既定のビルド方法で実行して入れたもの）でも、
  上の 1〜3 番目と xterm の項目を両方式で、ツールバーと同じメッセージで開く項目とシェルから起動する項目を direct 方式で行い、同じ結果でした。
- 確かめていないこと：実機、Wayland のウィンドウとして動いているアプリケーション、gedit そのもの、GTK+ 2 のアプリケーション、端末（VTE）、
  Qt のアプリケーション、uim のツールバーのメニューからの起動。

## ATOK パレット

`--aux` で入れていれば、ATOK を使う入力欄にフォーカスがある間、ATOK パレットが画面の右下に出ます。
ATOK X3 を IIIMF で使っていたときに出ていたツールバーです
（［ATOK］ボタン、入力文字種、変換モード、ローマ字/かな入力、変換タイプ、文字種、辞書、ATOK メニューなど）。

- パレットは、フォーカスのある入力欄の状態を示し、操作はその入力欄に効きます。
  - ［ATOK］ボタン：その入力欄の ATOK の ON/OFF。uim の側（ON/OFF の扱いとツールバーの表示）も合わせて変わります。
  - 入力文字種（「あ」）のメニュー：その入力欄の ATOK の入力文字種を変えます（「全角カタカナ」を選ぶと、以後の入力がカタカナになることを確かめました）。
  - そのほかのボタンと ATOK メニューは、ATOK 自身の機能で、ATOK にそのまま届きます。どれも個別には試していません。
- 出る時と消える時：
  - ATOK を使う入力欄が最初にフォーカスを得たときに、`atok.scm` がパレットの常駐プログラムを起動します
    （`uim-atok-tool palette`。中身は `uim-atok-aux` の palette モード）。出るまで数秒かかります。
  - ATOK を OFF にしても、ATOK を使わないウィンドウにフォーカスを移しても、パレットは淡色の表示で出たままです。
    ATOK X3 を IIIMF で使っていたときと同じ動きです（ATOK 本来の構成を同じ環境で動かして比べました）。
    OFF のときに隠すのは、ATOK プロパティの［パレット］の設定のはずです（試していません）。
  - その X ディスプレイで ATOK を使うアプリケーションがなくなって 60 秒たつと、パレットは消えます（常駐プログラムが終了します）。
  - 常駐プログラムが途中で終了したときは、ATOK を使う入力欄が次にフォーカスを得たときに起動し直します
    （同じアプリケーションからは 30 秒に 1 回まで）。
- パレットが出ているときは、Ctrl+F12 / Ctrl+F7 / Ctrl+F11 と uim のツールバーの「ATOK」メニューで、
  ATOK にキーを渡し、ATOK 自身がウィンドウを開きます（ATOK 本来の経路。ATOK が ON のとき）。
  文字パレットで［確定］した文字は、開いた入力欄に入ります。GTK+ の入力モジュールではその場で、それ以外では戻ったときに入るのは、前の節と同じです。
  ATOK が OFF のときのツールバーのメニューは、0.4.2 までと同じく `uim-atok-tool` で開きます。
- **ATOK 自身の候補ウィンドウ**：改造した uim を使っていれば、ATOK 自身の候補ウィンドウが入力位置に出ます
  次の 2 項目は、改造していない uim と、`atok-native-windows?` が `#f` のときの動作です。
- **候補ウィンドウ**：パレットが出ている入力欄では、ATOK は候補を uim に渡さず、ATOK 自身の候補ウィンドウを出そうとします
  （ATOK X3 を IIIMF で使っていたときの候補ウィンドウです）。ATOK はそれを入力位置の近くに出しますが、
  uim-atok の側には入力位置が分からないので、0.4.3 では画面の左上に出ていました。
  helper（direct 方式ではエンジン）がその中身を読み取って uim に渡し、uim の候補ウィンドウが入力位置に出ます。
  - ATOK 自身の候補ウィンドウの横に出る、同音語用例（候補ウィンドウで End）と解説（単漢字情報など）のウィンドウは出しません。
    その中身は、uim の候補の注釈として出します（次の項目）。
    ATOK がパレットと一緒に隠す、入力位置の近くのウィンドウがほかに 3 種類あり、それは出しません（何のウィンドウかは確かめていません）。
- **候補の注釈**：パレットが出ている入力欄では、ATOK が候補について示すものを、uim の候補の注釈（annotation）にします。
  uim の候補ウィンドウは、選んでいる候補の注釈を横に出します（uim の設定「註釈を有効にする」（`enable-annotation?`）、既定で有効）。
  - 解説：単漢字情報（読み、部首、画数、文字コードなど）のある候補。その候補を選んだときに出ます。
    ATOK 本来の構成では、候補を選んで少し（1.5 秒ほど）たってから ATOK に尋ね、横の窓に出していました。
    uim-atok は選んだときにすぐ尋ねるので、キーの応答と一緒に届きます。
  - 同音語用例：候補ウィンドウで End を押すと、ATOK が用例を持っている候補（「書く」「描く」など）に付きます。
    End を押すまでは付きません（ATOK がそのときにしか送らないため）。
  - ATOK の注記：「《今日の日付》」など、ATOK 自身の候補ウィンドウで候補の横に出ていたもの。
  - 確かめた候補ウィンドウ：GTK+ 3（`test/gtkview.c`）の縦型と、xterm（uim-xim）。横型・表形式、Qt、GTK+ 2 では確かめていません。
  - 注釈の窓の大きさは uim の候補ウィンドウが決めます。uim の GTK+ 3 の候補ウィンドウ（uim-xim が使う候補ウィンドウのプログラムも）では
    200×200（横型は 280×140）の固定で、収まらない分はスクロールします。GTK+ 3 のスクロールバーはマウスを乗せるまで出ないので、下が切れて見えます。
  - そのため単漢字情報は詰めて渡します：桁をそろえる空白を取る（「文字　　　：阿」→「文字：阿」）、値の無い行と空行を取る、
    辞書の名前（「単漢字情報 (C) 2007 株式会社ジャストシステム」）は最後に置く。
    それでも 17 行ほどあるので、GTK+ 3 の候補ウィンドウ（縦型、Xvfb）では「面区点」まで見え、残りの 3 行（Unicode、UTF-8、辞書の名前）はスクロールして読みます。
    注釈の窓にマウスを乗せるとスクロールバーが出て、ホイールで最後まで送れます（Xvfb で確かめました）。
- X のディスプレイごとに 1 つ出ます。WSLg の上で Xephyr を使う場合など、ディスプレイが 2 つあれば 2 つ出て、それぞれのディスプレイのウィンドウを示します。
- **入力欄がフォーカスを得た時点で ATOK のコンテキストを作るようになりました**。
  そのため、フォーカスを得ただけのアプリケーションでも helper が（direct 方式ではエンジンも）起動します。
- `~/.uim` に `(define atok-palette? #f)` と書くと、パレットを出しません。
  パレットの常駐プログラムが動かないので、ATOK 自身の窓も使えません。
- **パレットの窓だけを消す（ATOK 20.0.3.0 が必要）**：`(define atok-palette-window? #f)` と書くと、
  パレットの常駐プログラムは動いたまま、パレットの窓だけが出なくなります。ATOK 自身の候補・解説の窓は出ます。
  ATOK の状態は uim のツールバーで見てください。
  `(define atok-status-window? #t)` と書くと、ATOK が ON の間、入力位置の近くに ATOK の状態（「あ連R漢」など）の小さな窓が出ます。
  - どちらも、ジャストシステムの更新モジュールで入る ATOK 20.0.3.0 の機能です（下の「ATOK X3 の更新モジュール」）。
    `uim-atok-tool` が、ATOK の窓のプログラムの環境変数 `ATOK_DISABLE_PALETTE=t`、`ATOK_ENABLE_STATUS_WINDOW=t` にして渡します。
    メディアの 20.0.1.0 ではこの機能が無く、`uim-atok-tool` がそう知らせます（窓は出たまま）。
  - 変えたら、パレットの常駐プログラムを止めてください（`pkill -f 'uim-atok-aux.*palette'`。次にフォーカスを得たときに起動し直します）。
  - `uim-atok-tool` を直接使うときは `--palette-window on|off`、`--status-window on|off` で指定できます（指定しなければ `~/.uim` に従います）。
  - 確かめたこと（Xvfb）：パレットの窓が出ず、候補・解説の窓は出る。常駐プログラムは 80 秒たっても残っていた。
    状態の窓は 60×19 で、ATOK の候補ウィンドウと同じ点（入力位置）に出た。
    確かめていないこと：パレットを消したときの Ctrl+F10（ATOK のメニュー）、改造していない uim（入力位置が分からない）での状態の窓の位置。
- `DISPLAY` が設定されていないアプリケーションでは出ません。Wayland のアプリケーションでも `DISPLAY` があれば Xwayland の上に出るはずですが、試していません。
- 更新したあとはエンジン（direct 方式）が動いたままだとパレットは出ません（入力はできます）。アプリをすべて閉じるか、ログインし直してください。

仕組み：

- IIIMF では、ATOK はパレットを、フォーカスのある入力コンテキスト（アプリケーションのもの）に対する補助オブジェクトの描画命令として描き、
  パレットの操作はそのコンテキストへの値（aux setvalues）として受け取ります。これを受け持つのは、そのコンテキストを持つ IIIMF のクライアント
  （XIM サーバの iiim-xbe や GTK+ 2 のモジュール）でした。
  また ATOK は、そのクライアントの補助オブジェクトが GenericAux の開始に応えたコンテキストにだけ、パレットを描きます。
- uim-atok では、アプリケーションのコンテキストは helper（direct 方式ではエンジン）の中にあり、helper は X に接続していません。
  そこで `uim-atok-aux` を X のディスプレイごとに 1 個常駐させ（palette モード）、すべてのアプリケーションのコンテキストのために補助オブジェクトを受け持たせます。
  helper は、ATOK が自分のコンテキストに出した補助オブジェクトの命令をそのディスプレイの `uim-atok-aux` に中継し、
  補助オブジェクトの応答をコンテキストに返します（`relay/auxrelay.h`）。
  - `uim-atok-aux` は `$XDG_RUNTIME_DIR/uim-atok/aux-host-<ディスプレイ>` で待ち受けます（`XDG_RUNTIME_DIR` が無いときは `/tmp/uim-atok-<uid>/`）。
    helper とエンジンは、伝えることができたときに接続します。どちらも相手が同じユーザーのプロセスであることを `SO_PEERCRED` で確かめます。
  - direct 方式：helper がエンジンに、アプリケーションの X ディスプレイを伝え（`display`）、エンジンがディスプレイごとに中継します。
  - iiimd 方式：helper が自分で中継します。
    また helper は iiimd に、コンテキストの X ディスプレイとしてアプリケーションの `DISPLAY` を名乗るようになりました。
    iiimd は X ディスプレイ（または client group）ごとにコンテキストをまとめ（IIIMF の「デスクトップ」）、
    ATOK はパレットのプログラムと同じデスクトップのコンテキストにしかパレットを描かないためです。
  - 後から起動した `uim-atok-aux` には、helper がそれまでにコンテキストに出された開始の命令を繰り返します。
    補助オブジェクトがそれに応えたら、helper はそのコンテキストのフォーカスを ATOK にもう一度伝えます
    （ATOK がパレットのすべて（ON/OFF やモード）を描くのは、コンテキストがフォーカスを得たときなので）。
  - `uim-atok-aux` は、起動すると uim-helper-server に「`atok-palette-signal` が変わった」を送ります。
    フォーカスのある ATOK のコンテキストを持つプロセスの `atok.scm` が、helper に `focus` を送り直します。
    パレットの操作で ON/OFF やモードが変わったときは「`atok-state-signal` が変わった」を送り、
    `atok.scm` が helper に `state`（状態を返すだけの要求）を送って、uim 側の ON/OFF と表示を合わせます。
    文字パレットの文字がコンテキストに確定されたときは、0.4.2 と同じく `atok-aux-commit-signal` です。
  - パレットの［ATOK］ボタンは、IIIMF のクライアントが変換モードを切り替えていた（trigger notify）のと同じことを、helper がします。
  - 中継されるのは ATOK の補助オブジェクトとの間の値とモードです。アプリケーションで打った文字は通りません（文字パレットで選んだ文字は通ります）。
  - ATOK が補助オブジェクトに描かせる窓のうち、入力位置の近くに出るもの（候補ウィンドウなど）は中継しません（0.4.4、`relay/atokwin.h`）。
    候補ウィンドウの描画命令（候補の文字列、総数、現在の位置）は helper が読み取って、uim に渡す候補にします。
    同音語用例と解説の窓の命令からは、注釈を作ります。
    命令の形は、ATOK と補助オブジェクトの間のやりとりを記録して調べたものです。
  - ATOK の補助オブジェクトは、候補ウィンドウを出したときと、候補を選んで少したったときに、ATOK に尋ねます（後者で ATOK が解説を出します）。
    ATOK の候補ウィンドウを中継しないので、同じことを helper（direct 方式ではエンジン）がします。

確かめた範囲（Xvfb と openbox。アプリケーションは `test/gtkview.c`（GTK+ 3 のテキスト欄）と xterm（uim-xim 経由）。操作は xdotool、パレットの表示はスクリーンショットで確認）：

- Ubuntu 24.04（uim 1.8.8）と Debian 13 の chroot（uim 1.9.6。`install-system.sh --backend both --aux` を既定のビルド方法で実行して入れたもの）で、両方式：
  - ウィンドウがフォーカスを得るとパレットが出て、ON/OFF に従って表示が変わる。
  - パレットの［ATOK］ボタンで ON/OFF でき、uim もそれに合わせる（ON にしたあと打った文字は ATOK に入り、OFF にしたあとはそのまま入る）。
  - ウィンドウを 2 つ開いてフォーカスを移すと、パレットがそれぞれの状態を示す。後から開いたウィンドウでも同じ。
    片方をパレットで ON にしても、もう片方は変わらない。
  - Ctrl+F11 で文字パレットが開き、［確定］した文字が、前面にないアプリケーションのウィンドウにその場で入る。
  - Ctrl+F12 と Ctrl+F7 でプロパティと単語登録が開き、閉じられる。ATOK が OFF のとき、uim のツールバーと同じメッセージでプロパティが開く。
  - xterm（uim-xim）でも、パレットがその状態を示し、［ATOK］ボタンで ON/OFF できる。
- Ubuntu 24.04 で両方式：パレットの入力文字種のメニューで「全角カタカナ」を選ぶと、以後の入力がカタカナになる。
- Ubuntu 24.04 で direct 方式：
  - `uim-atok-aux` を止めると、ATOK の入力欄が次にフォーカスを得たときに起動し直す。ウィンドウを閉じると 61 秒後に終了し、ソケットも消える。
  - X のディスプレイ 2 つで同時に使うと、それぞれにパレットが出て、それぞれのウィンドウの状態を示す。
  - 0.4.2 のエンジンが動いたままのところでは、パレットを起動しない（入力は普通にできる）。
- Ubuntu 24.04 で両方式：`atok-palette?` を `#f` にすると 0.4.2 と同じ動作（文字パレットの文字がその場で入る）。
- 両方式：0.4.2 の helper との応答の比較（1,227 個ずつ）で相違なし。
- 中継に壊れたものを含むフレームを送る試験：ASan / UBSan 付きの `uim-atok-aux`（6,000 個）、エンジン（direct 方式）と iiimd 方式の helper（約 900 個と約 1,000 個。
  その間も普通の要求を送り続ける）で報告なし。そのあとも普通に動く。壊れた IIIMP 3,000 個（エンジン）でも報告なし。
- ATOK 本来の構成（iiimx と iiim-xbe、xterm）を同じ環境で動かし、パレットの出方を比べました
  （OFF でも、ATOK を使わないウィンドウにフォーカスがあっても出たまま。［ATOK］ボタンで OFF にすると、ほかのボタンが淡色になる）。

候補ウィンドウについて：
- Ubuntu 24.04 と Debian 13 の chroot で、両方式：同じキー列をパレットなしとパレットありで helper に送り、
  応答の候補（文字列、番号、現在の位置）を比べました。5 通りのキー列（ページ送り、PageDown/PageUp、↑↓、文節の移動、取り消しを含む）のうち 4 通りで一致。
  残る 1 通りの違いが、上に書いた「文節を伸ばしたあとの候補」です。
- Ubuntu 24.04（direct 方式）と Debian 13（両方式）で、`test/gtkview.c`（GTK+ 3）の入力位置のすぐ下に uim の候補ウィンドウが出て、パレットも出ています。
  Space を続けて押しても（Debian 13 の direct 方式で 60 ms ごと、Ubuntu では 150 ms ごと）、候補ウィンドウの選択がプリエディットに合っていました（スクリーンショットで確認）。

未検証：

- 実機（WSLg、Xephyr）、gedit そのもの、Wayland のアプリケーション、Qt、GTK+ 2、端末（VTE）、uim のツールバーそのもの。
- パレットの ATOK メニューから開くウィンドウ、そのほかのボタン（変換モード、ローマ字/かな、変換タイプ、文字種、辞書、メモ）。
- iiimd 方式で X のディスプレイが 2 つあるとき：iiimd の中に ATOK のデスクトップが 2 つできます
  （0.4.2 でも、ATOK のウィンドウを開いている間はそうでした）。学習データへの影響は調べていません。
- パレットの位置（ATOK の設定どおりの画面の右下）、HiDPI、長時間の常用。

## ATOK 自身の窓（uimにパッチを当てる必要あり）

ATOK パレットが出ている入力欄で、ATOK 自身の候補ウィンドウ（ATOK X3 を IIIMF で使っていたときの、「候補」の見出しの窓）を、
入力位置のすぐ下に出せます。ATOK がその窓を出す位置を決めるには、アプリケーションの入力位置（テキストカーソル）が要ります。
それを知っているのは uim のブリッジ（GTK+ の入力モジュール、uim-xim など）だけで、uim 1.9.6 にも上流の 2.0.0 にも、
それを入力メソッドに渡す仕組みがありません。そこで uim に `uim_set_cursor_location()` を足すパッチを `uim-patch/` に入れました
（上流の master 向けと、Debian 13 の 1.9.6 向け。上流への pull request にする予定のものです）。
- 対応するブリッジは GTK+ 3 の入力モジュールと uim-xim のみ、Qt と GTK+ 4 は未実装

### 試し方（Debian 13）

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
- **`LD_LIBRARY_PATH` を `/opt/uim-196` のライブラリに向けないでください。**こうして作った uim は、`LD_LIBRARY_PATH` が設定されていると、
  起動時に Scheme のファイルを読むところで落ちました（`uim-sh` でも、システムの `uim-sh` にこのライブラリを読ませても。システムの uim だけのときは落ちません。原因は調べていません）。
  `/opt/uim-196` のプログラムとモジュールは、RUNPATH で自分のライブラリを見つけます。
- uim-atok は`install-user.sh` をやり直してください（`atok.scm` が変わったため）。direct 方式では古いエンジンが残らないよう、ログインし直すのが確実です。

### 設定（`~/.uim`）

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
| `'auto`（既定） | ATOK の GTK+ 2.16 対応モジュールが入っていなければ読ませる |
| `#t` | いつも読ませる（対応モジュールが入っていても害はありません） |
| `#f` | 読ませない |

ATOK パレットを出す常駐プログラムと、`uim-atok-tool` で開くプロパティなどの窓のどちらにも効きます。
変えたら、パレットの常駐プログラムを止めてください（`pkill -f 'uim-atok-aux.*palette'`。次にフォーカスを得たときに起動し直します）。
`uim-atok-tool` を直接使うときは `--gtk-fix auto|on|off` で指定できます（指定しなければ `~/.uim` の `atok-gtk-fix` に従います）。

### 解説と同音語用例の窓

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
- `'auto` は `jsgtkext.so` に `gtk_orientable_set_orientation` の名前があるかで、対応モジュールが入っているかを見分けます。
- GTK+ 2.15 より前（`gtk_orientable_set_orientation` が無い）と、`jsgtkext.so` 以外からの `gtk_type_class()` では何もしません。
- 対応モジュールは公開元から入手できれば、入れておくのが本筋です。`install-system.sh --gtk216 パス` で入れられます。
  uim-atok はそのファイルを配布しません。`uim-atok-gtkfix.so` は、入れていない環境のためのものです。
- ATOK のほかの更新モジュールは、下の「ATOK X3 の更新モジュール」にまとめました。

### 仕組み

- uim：ブリッジが、カーソルが動いたと知るたびに `uim_set_cursor_location(uc, x, y, 幅, 高さ)`（画面の座標）を呼ぶ。
  入力メソッドは `register-im` のあとに `im-set-cursor-location-handler!` でハンドラを入れる（`register-im` の引数は変えていない）。
  ハンドラを持たない入力メソッドは呼ばれない。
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

## ATOK X3 の更新モジュール

ジャストシステムは ATOK X3 for Linux の更新モジュールを公開していました（2008〜2011 年）。
ジャストシステムのホームページから入手してください。

| モジュール | 中身（確かめたもの） | uim-atok での扱い |
|---|---|---|
| アップデートモジュール（`atokx3up2.tar.gz`、2009-03-03 更新版） | ATOK の部分：`atokxup-20.0-3.0.0.i386.tar.gz`（ATOK 20.0.3.0。変換エンジン 2 個、パレットとプロパティとクリックパレットのプログラム、ヘルプ 2 ページ、サンプル 1 個）。IIIMF の部分：iiimd と IIIMF の GTK+ 入力モジュール（js3） | **ATOK の部分を入れる**。IIIMF の部分は入れない |
| GTK+ 2.16 対応モジュール（`atokx3gtk216.tar.gz`、2009 年） | `jsgtkext.so` 1 個 | `--gtk216` を指定したときだけ入れる（上の「解説と同音語用例の窓」）。入れなくても `uim-atok-gtkfix.so` で直る |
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
- 入っていると、`atok-gtk-fix` の `'auto`（既定）は `uim-atok-gtkfix.so` を読ませません。
- 元に戻すには、メディアの tarball のディレクトリを渡して `install-system.sh` を実行し直します（メディアの `jsgtkext.so` に戻ります）。
- 確かめたこと（Xvfb）：単独で入れて、また TARBALL_DIR・`--update` と一緒に入れて、解説と同音語用例の窓が正しく出る（direct、iiimd）。`uim-atok-gtkfix.so` は読まれない。
  メディアだけで入れ直すと元の `jsgtkext.so` に戻る。中身の違う tarball（元の `jsgtkext.so` を詰めたもの、ATOK X3 本体の tarball）は止まる。
- 入れたあとは、アプリケーションとパレットの常駐プログラムを起動し直してください（direct 方式ではログインし直すのが確実です）。

js3 の iiimd について：「デスクトップにログインしているユーザーとは異なるユーザーで GTK+ アプリを起動できない現象」の回避として、
接続してきた相手の uid を確かめる処理を外したものです（モジュールに同梱のソースの差分 `permitotheruser.patch` のとおり。
iiimd のバイナリからも、その処理に使う `getsockopt` の呼び出しが無くなっています）。
uim-atok の iiimd 方式では、ほかのユーザーの学習データを読み書きできるようになるので使いません（下の「セキュリティ」）。

## セキュリティ

どちらの方式でも、2007 年の非公開バイナリ（ATOK）が打鍵のすべてを処理します。
上に書いたとおり、ATOK 自身のコードに範囲外の読み出しがあります。
違うのは、それがどの権限で、何と一緒に動くかです。

### direct 方式

ATOK はエンジンのプロセスの中で、自分のユーザー権限で動きます。
エンジンは起動直後に自分を隔離します（Landlock）。

1. ファイルは、システムのディレクトリ（`/usr`、`/lib`、`/etc`、`/opt/atokx3` など）の読み取りと、
   データディレクトリとランタイムディレクトリへの書き込みだけを許す。
   ホームディレクトリのほかの場所には、読み書きとも届かない。
2. TCP の connect/bind を全面禁止する（カーネル 6.7 以降）。
3. 抽象 unix ソケットと、サンドボックス外へのシグナルを禁止する（6.12 以降）。

エンジンのソケットは、自分だけが入れるディレクトリ（0700）の中にあります。
エンジンと helper は、相手が同じユーザーであることを `SO_PEERCRED` でも確かめます。

ATOK は起動時に `/tmp/atokx3logd`（unix データグラム）へ接続を試みます。ログ用です。
既定の設定では、そこにソケットを置いて待ち受けても何も送られてきませんでした。
パスへの unix ソケット接続は Landlock では止まりません。

### iiimd 方式

ATOK は iiimd の中で、ユーザー iiim の権限で動きます。
加えて、iiimd と IIIMF クライアントライブラリ（libiiimcf、r3104）も 2007 年のコードです。
同梱のクライアントライブラリについて、実物で確かめたこと：

- unix ソケットにつながらないと、指定に関係なく `localhost:9010`（TCP）へ接続しにいく。
  そこで待ち受けている相手に、ユーザー名を含む接続要求を送る。
  相手が IIIMP を話せば、以後のキー入力はその相手に渡る。
- 相手がハンドシェイクの途中で切断すると、ライブラリが二重解放で異常終了する。
- サーバの要求でクライアント側のファイルを操作する機能（IM_FILE_OPERATION）は、このビルドには入っていない。

iiimd のソケットは 0777 です。
IIIMP のユーザー名はクライアントが名乗るものですが、メディアの iiimd（iiimf-server trunk_r3104-js1）は、
unix ソケットでつないできた相手の uid と照合し、違えば受け付けません
（確かめたこと：グループ iiim のユーザーが、別のユーザーや root を名乗ってつなぐと拒否された）。
ジャストシステムの更新モジュールの iiimd（js3）は、この照合をしません。
js3 では、ソケットに届く人は誰でも、どのユーザーの名前でも学習データを読み書きできました（同じ試験で確かめました）。
`install-system.sh` は js3 を入れず、入っていれば警告します（上の「ATOK X3 の更新モジュール」）。

次の 3 層で守ります。

1. **helper の自己隔離（Landlock）。**
   起動直後に、TCP の connect/bind を全面禁止する。
   ファイルは、システムのディレクトリの読み取りだけを許す。
   書き込みはどこにもできず、ホームディレクトリには読み書きとも届かない。
2. **TCP 接続の拒否。**
   接続後に、ライブラリが TCP ソケットを開いていたら接続を捨てる。
   Landlock が TCP を止められないカーネル（6.7 より前）のための保険です。
3. **iiimd に届く相手を絞る。**
   `/run/iiim` を 0750 にし、グループ `iiim` のメンバだけがソケットに届くようにする。
   iiimd は専用のネットワーク名前空間で動かす（`PrivateNetwork=yes`）。

残る点：

- グループ `iiim` のメンバは、iiimd（2007 年のコード）にどんな IIIMP のメッセージでも送れます。
  iiimd か ATOK の不具合を突かれると、ユーザー iiim の権限で動くそのプロセスの中にある、ほかのユーザーの学習データに届くおそれがあります（調べていません）。
- TCP でつないだときの名乗りの照合は試していません（3 層目で、iiimd に TCP では届きません）。
- 0.5.1 までのこの節には「ユーザー名は自己申告で、メンバ同士は互いの名前で学習辞書を読み書きできる」と書いていました。
  メディアの iiimd については誤りでした（0.5.2 で試して直しました）。

### 共通

ATOK パレットの中継（0.4.3）：`uim-atok-aux` が `$XDG_RUNTIME_DIR/uim-atok/aux-host-<ディスプレイ>`（0700 のディレクトリの中）で待ち受け、
接続してきた相手が同じユーザーであることを確かめます。direct 方式のエンジンと iiimd 方式の helper は、サンドボックスに入ったままこのソケットに接続します
（パスへの unix ソケット接続は Landlock では止まりません。サンドボックスの範囲は変えていません）。
中継されるのは ATOK の補助オブジェクトとの間の値とモードで、アプリケーションで打った文字は通りません。

カーネルが Landlock に対応していないときは隔離なしで動き、uim が 1 度だけ通知します。
それを許さない場合は `--require-sandbox` を使ってください。
同じユーザー権限で動く別のプロセスは、もともとそのユーザーのファイルに届くので対象外です。

## 制約・既知の問題

両方式に共通：

- **候補は ATOK が見せる 1 ページ単位です。**
  1 ページは候補 9 件（1〜9 番）と、最後の「0 番」の行です。
  ATOK はページ単位の情報しか出さないので、候補総数は表示できません。
  ページが変わるたびに uim の候補窓を作り直します。
- **各ページの最後の「0 番」の行は、ATOK の省入力候補です。**
  Space や矢印キーではこの行に移動できません（ATOK は 1〜9 番の間を動きます）。
  0 キーを押すと、省入力の候補の一覧に切り替わります。その一覧の 0 番は、元の候補に戻る行です。
  候補が 9 件に満たないページでも、この行の番号は 0 です。
  これは ATOK の設定によるものです（ATOK プロパティの［入力・変換］シート、［省入力・推測変換］の
  ［省入力候補を候補ウィンドウに追加する］。ATOK のヘルプ「候補ウィンドウに省入力候補を追加表示する」）。
  ATOK プロパティは `uim-atok-tool property` で開けます（上の「ATOK のプロパティと単語登録」）。
- **候補の番号は ATOK が付けたものをそのまま表示します。**番号のキーを押すと、その候補が選ばれます。
- **候補のクリックは、その候補の番号のキーを ATOK に送る実装です。**
  そのため、1〜9 番はクリックすると即確定になり、0 番は省入力の候補の一覧に切り替わります。
- **ATOK 自身のウィンドウは `uim-atok-tool` か、ATOK パレットを通して開きます（`--aux` で入れたとき）。**
  プロパティ、単語登録、文字パレットは開いて使えるところまで確かめました。辞書ユーティリティは試していません。
  ATOK パレットは、ATOK を使う入力欄にフォーカスがある間出ます。
- **OFF にすると、入力中の文字は確定されます。**
  ATOK は、変換モードを切られると入力中の文字を捨てます。
  全角/半角キーでも、ツールバーからの OFF でも同じです。
  そこで、OFF にする前に Enter を送って確定します。
  それ以外の OFF キー（Shift+Space など）は、入力中は ATOK に渡します
  （Shift+Space は変換になります）。
- **かな入力には対応していません。**
- **helper が異常終了すると、その時のキー 1 つは変換されずにアプリへ渡ります。**
  次のキーで helper を起動し直します。
  uim には SIGPIPE を止める手段がないため、書き込む前に helper の生死を確かめています。
  確認と書き込みの間に helper が落ちた場合は、SIGPIPE を無視していないアプリが終了します。
- **helper がアプリより長く残ることがあります。**
  helper はアプリとのパイプが閉じると終了します（通常は 2 秒ほど）。
  uim の `process-io` はパイプを close-on-exec にしないので、
  アプリが起動した子プロセスがパイプを引き継いでいる間は、helper が残ります。
- **入出力は同期です。**
  相手（エンジン、iiimd）が 10 秒応答しないと、アプリがその間止まります。
- **i386 の 32bit time_t です（2038 年問題）。**
- **uim-gtk3 1.8.8 には Wayland で候補窓が原点に残るバグがあります。**
  候補窓が出ている間にアプリがカーソル位置を通知すると、
  `layout_candwin()` が毎回 `gtk_window_set_transient_for()` を呼び、
  GDK がポップアップのサブサーフェスを作り直します。
  VTE はプリエディットが変わるとその場でカーソル位置を通知するので、
  「プリエディット更新 → 候補窓を閉じる」の順だと、作り直された候補窓が
  閉じずに親ウィンドウの原点に残ります。
  atok.scm は anthy.scm と同じく「候補窓を閉じる → プリエディット更新」の順にして回避しています。
  根本の修正は upstream の 12318a8（#320）です。
- **Wayland での表示はブリッジ次第です。**
  候補窓の位置など、Wayland 上の見え方は使っている uim のブリッジ
  （gtk3 immodule、qt5、uim-fep など）の挙動に従います。

direct 方式：

- **エンジンは、同じ学習データに対して 1 個しか動きません。**
  別のログインセッションが別の `XDG_RUNTIME_DIR` でエンジンを動かしていると、
  後から来たほうは「ATOK user data … is in use by another engine」になります
  （`su` や cron の中から使ったときなど）。
- **エンジンが異常終了すると、入力中の文字は失われます。**
  次のキーで helper がエンジンを起動し直し、uim が入力欄ごとにコンテキストを作り直します。
  前のエンジンのログは `engine.log.old` に残ります。
- **エンジンを起動できなかったときは、15 秒のあいだ起動をやり直しません。**
  キーのたびにアプリが止まらないようにするためです。

iiimd 方式：

- **systemd ユニットの hardening は、systemd そのものでは未検証です。**
  同等の名前空間とマウントでは iiimd と ATOK が動きました。
  `ProtectSystem` や `PrivateNetwork` などが原因で iiimd が起動しない場合は、その行を外してください。
- **ATOK パレットが出ていない入力欄で、候補ウィンドウが出ているときに End（ATOK では同音語用例への切り替え）を押すと、
  そのあと iiimd が SIGSEGV で終了します**（試験では、次に起動した helper が使い始めたところで。Xvfb の試験で見つけました。0.4.3 でも同じです）。
  入力中のコンテキストはすべて失われます。パレットが出ている入力欄では起きませんでした。direct 方式でも起きませんでした。
  付属の systemd ユニットは `Restart=on-failure` なので起動し直すはずですが、確かめていません。

## トラブルシュート

```sh
# どちらの helper にも使える。uim なしで ATOK まで通るかを見る
test/helpertest.py --helper /usr/local/libexec/uim-atok-helper-direct -- "Zkanji ."
test/helpertest.py --helper /usr/local/libexec/uim-atok-helper-iiimd  -- "Zkanji ."
#  → ((uim-atok-helper . #t) (version . "0.4.3") (sandbox . full) (engine . direct) (aux-relay . #t))
#     … 最後のほうに (commit "感じ") などが出れば ATOK まで通っている
#     （Z=ON、空白=変換、.=Enter。ほかの記号はファイル先頭の説明を参照）
./test/uimtest "Zkanji  ."            # libuim 経由の E2E（Z=全角/半角, .=Enter）

# direct 方式
cat "$XDG_RUNTIME_DIR/uim-atok/engine.log"                   # エンジンのログ
pgrep -u "$(id -u)" -fa 'uim-atok-helper-direct --engine'    # エンジンが動いているか
pkill -u "$(id -u)" -f 'uim-atok-helper-direct --engine'     # エンジンを止める（辞書を閉じて終了する）

# iiimd 方式
systemctl status iiimd-atok           # iiimd が動いているか
ls -l /run/iiim/.iiimp-unix/9010      # ソケットがあるか（見えなければグループを確認）
id -nG | tr ' ' '\n' | grep -x iiim   # このセッションがグループ iiim に入っているか
```

direct 方式でうまくいかないとき：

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

iiimd 方式でうまくいかないとき：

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

どちらの方式の問題か分からないときは、もう一方の方式に切り替えて同じ操作をしてみてください。
両方で起きるなら、ATOK か atok.scm か uim のブリッジの側です。
`test/difftest.py` は、同じ要求列を 2 つの helper に流して応答を比べます（ファイル先頭の説明を参照）。

ATOK 自身の候補ウィンドウが出ず、uim の候補ウィンドウのままのとき：

- アプリケーションが改造した uim のモジュールで動いているか：GTK+ 3 は `uim-cursor-run` から起動したか。
  xterm などは `/opt/uim-196/bin/uim-xim` が動いているか（`pgrep -fa uim-xim`）。
- `echo hello | /usr/local/libexec/uim-atok-helper-direct` の応答に `(spot . #t)` があるか。
- ATOK パレットが出ているか（パレットが出ていない入力欄では、ATOK は候補を uim に渡します）。
- `~/.uim` で `atok-native-windows?` を `#f` にしていないか。
- Wayland で動いているアプリケーションではないか（GTK+ 3 なら `GDK_BACKEND=x11` で X にできます）。

ATOK 自身の候補ウィンドウが画面の左上に出るとき（0.5.0）：0.4.5 以前の `uim-atok-aux` が動いています。
`pkill -f 'uim-atok-aux.*palette'` で止めてください（次にフォーカスを得たときに起動し直します）。

`install-system.sh` が「/usr/bin/iiimd is the iiimd of JustSystems' update modules」と警告したとき：
更新モジュールの導入スクリプトか、dpkg 1.15.8 対応 deb パッケージで iiimd が js3 に替わっています。
メディアの tarball のディレクトリを渡して `install-system.sh` を実行し直すと、メディアの iiimd に戻ります（「ATOK X3 の更新モジュール」）。
dpkg に `iiimf-server` が登録されている場合は、その登録は残ったままです（`dpkg -l 'iiimf*'` で見られます）。

解説や同音語用例の窓の文字が 1〜2 字ごとに折り返すとき：

- `uim-atok-tool --verbose palette` をそのディスプレイのシェルから実行し（先に上の `pkill` で常駐プログラムを止める）、
  `ATOK's windows get …uim-atok-gtkfix.so` か `jsgtkext.so is ATOK's update for GTK+ 2.16` が出るかを見る。
- 常駐プログラムに渡っているか：`tr '\0' '\n' < /proc/$(pgrep -f jp.co.justsystem.atokx3.BasicAux | head -1)/environ | grep LD_PRELOAD`。
- `~/.uim` で `atok-gtk-fix` を `#f` にしていないか。`/usr/local/lib/uim-atok/uim-atok-gtkfix.so` があるか（`install-system.sh --aux` で入ります）。

ATOK パレットが出ないとき：

- `echo hello | /usr/local/libexec/uim-atok-helper-direct` の応答に `(aux-relay . #t)` があるか。
  無ければ上の `pkill` でエンジンを止めてください（次のキーで新しいエンジンが起動します）。
- 常駐プログラムがいるか：`ls "$XDG_RUNTIME_DIR"/uim-atok/aux-host-*` と `pgrep -fa 'uim-atok-aux.*palette'`。
- 常駐プログラムのメッセージを見る：そのディスプレイで `uim-atok-tool --verbose palette` をシェルから実行する
  （ほかのが動いていれば、すぐに終わります。先にそれを止めてください）。
  アプリケーションの環境に `UIM_ATOK_TOOL_VERBOSE=1` を入れておくと、`atok.scm` が起動したときのメッセージがアプリケーションの stderr に出ます。
- 中継を見る：direct 方式は `atok-helper-args` に `"--trace-aux"`（エンジンのログに出ます）。
  iiimd 方式は、アプリケーションの環境に `UIM_ATOK_TRACE_AUX=/tmp/ファイル名`（helper がそのファイルに書きます）。

`test/uimtest.c` のビルド：`gcc -o uimtest test/uimtest.c $(pkg-config --cflags --libs uim)`

`test/gtkview.c` は、GTK3 の GtkTextView 1 個のウィンドウです。文字が入った時刻と、そのときウィンドウが前面だったかをファイルに書きます
（文字パレットの［確定］がその場で届くかを見るのに使いました）。
ビルド：`gcc -o gtkview test/gtkview.c $(pkg-config --cflags --libs gtk+-3.0)`、実行：`GTK_IM_MODULE=uim GTKVIEW_LOG=/tmp/view.log ./gtkview`

`test/wltest.c` は、GTK3 の GtkTextView か VTE（`USE_VTE=1`）にキーを流し込み、
候補窓の位置をスクリーンショットで確かめるためのものです。
撮影には `SHOT_CMD` で指定したコマンドを使います。

## helper のプロトコル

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
応答の `(atokwin . #t)`（ATOK 自身の候補ウィンドウが出ている）、`hello` の応答の `(spot . #t)` が加わりました（上の「ATOK 自身の窓」）。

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
- `uim-patch/`：uim に入力位置を入力メソッドへ渡す仕組みを足すパッチ（上流の master 向けと Debian 13 の 1.9.6 向け）と、
  1.9.6 を `/opt/uim-196` に入れる `build-uim-1.9.6.sh`。パッチは uim と同じライセンスです。
- `systemd/iiimd-atok.service`：iiimd 方式のユニット。
- `tools/`：インストールと学習データの複写、`uim-atok-tool`。
  `fetch-iiimf.sh` と `build-binaries.sh` は ATOK X3 なしでのビルド。
  `atokx3-install` は ATOK X3 のパッケージを作るコマンド、`atokx3-media.sh` はそれと `install-system.sh` が共有する、
  メディアと更新モジュールの探すためのスクリプト。
- `debian/`：deb パッケージ。`man/`：`atokx3-install` と `uim-atok-tool` の man ページ。
- `.github/workflows/build.yml`：GitHub Actions でのビルドとパッケージ作りの確かめ（できたものは置かない）。
- `test/`：`helpertest.py`（helper を手で動かす）、`difftest.py`（2 つの helper の比較）、
  `reset-atok-data.sh`（その比較のためのフック）、`canna/`（Canna LE での確認）、`uimtest.c`、`wltest.c`、`gtkview.c`、
  `iiimp-fuzz.py`（direct 方式の IIIMP の受け口に壊れたメッセージを送る）。

## ATOK X3 なしでのビルド

GitHub の CI やパッケージ作りのように、ATOK X3 のメディアが無い所で i386 のプログラムをビルドする方法です。
利用者が使う `install-system.sh` は今までどおり、メディアの IIIMF でビルドします。

```sh
tools/build-binaries.sh build/out
```

- `tools/fetch-iiimf.sh` が、Debian の im-sdk 12.3.91-6.5 の i386 のパッケージ 4 個（`libiiimcf3`、`libiiimp1`、
  `libiiimcf-dev`、`libiiimp-dev`）を snapshot.debian.org から取り、SHA-256 を確かめて `build/iiimf/root` に展開します。
  システムにはインストールしません（Debian 13 に無い古い依存を満たす必要がありません）。SHA-256 が違えば止まります。
- そのヘッダとライブラリで、helper 2 つ、`uim-atok-aux`、`uim-atok-gtkfix.so` を `build/out` にビルドします。
  どれも i386 で、RPATH・RUNPATH が無いことを確かめます。
- 要るもの（amd64 の Debian 13）：`make`、`gcc-multilib`、`libc6-dev-i386`、`libx11-dev:i386`、`binutils`、`curl`（か `wget`）。
- `.github/workflows/build.yml` は、Debian 13 のコンテナでこれを実行し、できたものを成果物として残します。ATOK X3 の何も使いません。

deb パッケージを作る：

```sh
# i386 の Debian 13 の中で
sudo apt install --no-install-recommends build-essential debhelper libx11-dev curl ca-certificates
dpkg-buildpackage -us -uc -b

# amd64 の Debian 13 で（クロスビルド）
sudo dpkg --add-architecture i386 && sudo apt update
sudo apt install --no-install-recommends debhelper gcc-multilib libc6-dev-i386 \
    libx11-dev:i386 binutils-i686-linux-gnu curl ca-certificates
dpkg-buildpackage -a i386 -d -us -uc -b
```

- クロスビルドでも、プログラムは `gcc -m32`（gcc-multilib）でビルドします。i386 向けのクロスコンパイラ（crossbuild-essential-i386）は要りません
  （gcc-multilib と同居できません）。`binutils-i686-linux-gnu` は、`dh_strip` と `dh_dwz` が使います（gcc-multilib と同居できます）。
  足りなければ、ビルドの最初にその旨を出して止まります。
- `-d` はビルド依存の確かめを飛ばします（`Build-Depends` はネイティブのビルドの書き方です）。
- ソースの形式は `3.0 (quilt)`、版は `0.9.0-1` です。上の `-b`（バイナリだけ）はこのツリーだけで作れます。
  ソースパッケージ（`-S`）も作るときは、同じ版のソースの tar.gz を `../uim-atok_0.9.0.orig.tar.gz` として置きます。
- テストを動かせないという dh の警告が出ますが、止まりません。
- できるパッケージは 2 つの方法で同じでした（依存関係、Multi-Arch、ファイルの一覧。バイト単位では比べていません）。

Debian の im-sdk と ATOK X3 の IIIMF について（確かめたこと）：

- Debian の 12.3.91 は iiimf-12.3.91-svn2814（2005-10）に、X と GTK+ のクライアント側の修正をいくつか足したもの。
  ATOK X3 の IIIMF は trunk r3104（2006-11）にジャストシステムの修正を足したもので、uim-atok が使う部分はこちらが新しい。
- ライブラリの soname は同じ（`libiiimcf.so.3`、`libiiimp.so.1`）で、シンボルの版はどちらにも無い。
  uim-atok のプログラムが使う関数 43 個は両方にある。ヘッダの違い（`IIIMCF_ATTR_CLIENT_GROUP` の追加など）は、uim-atok が使う値を変えない。
- Debian のものでビルドしたプログラムは、実行時には ATOK X3 の IIIMF（`/usr/lib`）を使う。
  helper の応答（両方式）は、メディアの IIIMF でビルドしたものと同じだった。ATOK 自身の窓（解説、同音語用例、パレット）も同じに出た。
- uim-atok の IML（`helper-direct/iml`、`include`）も、Debian の im-sdk と同じ svn2814 のもの（同じファイルはバイト単位で同一）。

## アンインストール

deb パッケージで入れたとき：

```sh
sudo apt purge uim-atok uim-atok-direct uim-atok-iiimd uim-atok-aux
sudo apt purge atokx3 atokx3-gui atokx3-iiimf-client atokx3-iiimf-server atokx3-installer  # ローカルのリポジトリも消える
sudo apt autoremove                       # libpangox、GTK+ 2 の i386 版など
rm -rf ~/.local/share/uim-atok            # direct 方式の学習データも要らなければ
sudo deluser iiim; sudo rm -rf /var/lib/iiim   # iiimd 方式の学習データも要らなければ（要るなら先に複写する）
```

`install-system.sh` で入れたとき：

```sh
uim-module-manager --unregister atok --path ~/.uim.d/plugin; rm ~/.uim.d/plugin/atok.scm
pkill -u "$(id -u)" -f 'uim-atok-helper-direct --engine'
sudo rm -f /usr/local/libexec/uim-atok-helper* /usr/local/libexec/uim-atok-aux /usr/local/bin/uim-atok-tool
sudo rm -rf /usr/local/share/uim-atok /usr/local/share/doc/uim-atok /usr/local/lib/uim-atok
rm -rf ~/.local/share/uim-atok            # direct 方式の学習データも要らなければ
sudo apt-get remove libpangox-1.0-0:i386  # --aux で入れたとき。GTK+ 2 などは apt autoremove で
```

iiimd 方式を外す：

```sh
sudo systemctl disable --now iiimd-atok; sudo rm /etc/systemd/system/iiimd-atok.service
sudo rm -f /usr/local/libexec/uim-atok-helper-iiimd
sudo userdel iiim; sudo groupdel iiim
sudo rm -rf /var/lib/iiim                 # iiimd 方式の学習データ。要るなら先に複写する
```

ATOK X3 と IIIMF のファイルを消す（両方式とも使わなくなったあと）：

```sh
sudo xargs -d '\n' -a /var/lib/uim-atok/manifest rm -f
```

## ライセンス

Copyright (c) 2026 Masahito Omote

uim と同じ 3 条項 BSD ライセンスです。全文は `LICENSE` にあります。

`helper-direct/iml/` と `helper-direct/include/` は別です。
im-sdk 12.3.91（IIIMF の公開実装）の IML ライブラリで、Sun Microsystems の MIT/X 系ライセンスのまま同梱しています。
対象のファイルと許諾文は `LICENSE` に、手を入れた箇所は `helper-direct/iml/README` にあります。

ATOK X3 for Linux と IIIMF のバイナリは、この配布物に含まれていません。利用者が製品のメディアから入れます。
このソフトウェアは株式会社ジャストシステムとは関係のない非公式のものです。「ATOK」は同社の登録商標です。

## Claude の使用について

コードの作成支援と検証に、Anthropic の AI「Claude」を使用しました。

## 変更履歴

- `CHANGELOG.md`：公開してからの変更。
- `CHANGELOG-pre-release.md`：公開前の開発版（0.1.3〜0.6.0）の変更。
