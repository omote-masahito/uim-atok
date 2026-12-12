# deb パッケージで導入する

Debian 13 amd64 向けの deb パッケージです。このソースから作る uim-atok のパッケージ 5 個と、
利用者のメディアからその場で作る ATOK X3 のパッケージ 4 個に分かれます。
uim-atok のパッケージは配布していないため、[ATOK X3 なしでのビルド](build.md)の手順で作ってください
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

## パッケージをインストールする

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

## atokx3-install の処理

1. メディア（最上位のディレクトリ。`ATOKX3/bin/tarball` を見る）か、tarball を置いたディレクトリから、
   ATOK X3 と IIIMF（protocol-lib、client-lib、server）の i386 の tarball を探す。
   選び方と調べ方は `install-system.sh` と同じです（同じ `tools/atokx3-media.sh` を使います）。
   iiimf-server は接続してきた相手を確かめるもの（メディアの js1）だけを使い、
   更新モジュールは ATOK の部分だけを使います（[ATOK X3 の更新モジュール](updates.md)）。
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

## パッケージの構成

- helper と `uim-atok-aux` は i386 のパッケージで、`Multi-Arch: foreign` です。amd64 の Debian に i386 のまま入り、
  `uim-atok`（all）の依存を満たします。
- パッケージの中のパスは `/usr`（`/usr/libexec`、`/usr/bin`、`/usr/lib/uim-atok`、`/usr/share/uim`）です。
  `install-system.sh` が入れる `/usr/local` のものとは別です。
- `uim-atok-iiimd` は、ユーザーとグループ `iiim` と `/var/lib/iiim` を作り、`iiimd-atok.service` を有効にして起動します。
  ja_JP.UTF-8 ロケールが無ければ、その旨を表示します（`dpkg-reconfigure locales` で足す。依存にはしていません。
  i386 のパッケージから `locales` に依存すると、apt が `locales-all` を選ぶためです）。
  パッケージを purge しても、ユーザー `iiim` と学習データ（`/var/lib/iiim`）は消しません。
- ビルドは、i386 の Debian 13 の中での `dpkg-buildpackage -b` か、amd64 の Debian 13 からのクロスビルド
  `dpkg-buildpackage -a i386` です（`debian/`。[ATOK X3 なしでのビルド](build.md)）。
  IIIMF のヘッダとライブラリは、ビルドのときに Debian の im-sdk 12.3.91 を取って使います。ネットワークが要ります。
- GitHub Actions（`.github/workflows/build.yml`）は、`i386/debian:trixie` のコンテナでパッケージが作れることと
  lintian の結果を確かめます。できたパッケージは成果物にもリリースにも置きません。

## install-system.sh から deb パッケージへ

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
  [アンインストール](uninstall.md)の `manifest` の行で、パッケージのファイルを消してしまわないためです。
- 学習データはそのまま使えます（direct 方式は `~/.local/share/uim-atok`、iiimd 方式は `/var/lib/iiim`）。
- ATOK X3 をパッケージで入れたあとは、`install-system.sh` に tarball（`TARBALL_DIR`、`--update`、`--gtk216`）を渡すと中止します。
  パッケージのファイルを上書きしてしまうためです。

## 関連資料

[README](../README.md) ／ [ATOK X3 なしでビルドする](build.md) ／ [ATOK X3 の更新モジュール](updates.md) ／ [アンインストール](uninstall.md)
