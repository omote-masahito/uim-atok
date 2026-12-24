# ATOK X3 なしでビルドする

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
- GitHub Actions（`.github/workflows/build.yml`）は Debian 13 のコンテナでビルドを検査します。生成物は配布しません。

## deb パッケージのビルド

```sh
# i386 の Debian 13 の中で
sudo apt install --no-install-recommends build-essential debhelper libx11-dev curl ca-certificates
dpkg-buildpackage -us -uc -b
```

i386 環境の代わりに amd64 でクロスビルドする場合は、次のコマンドを使います。

```sh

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

## テスト

```sh
sudo apt install uim ruby       # uim-sh と、ruby に付属する test-unit
test/run-test.rb                                 # すべて
test/run-test.rb test/scheme/test-atok-key.scm   # ファイルを選ぶ
```

- `test/scheme/` は `scm/atok.scm` の単体テストです。uim の `test2/` と同じく、SigScheme の `unittest` を使い、`uim-sh` で動かします。
- `test/ruby/test-atok-im.rb` は、`uim-sh` で動く `atok.scm` に偽の helper（`fake-helper.rb`）をつなぎます。ATOK X3 は要りません。
- `test/ruby/test-helper.rb` は helper そのもののテストです。ATOK X3 が無ければ、変換のテストは省きます。
- `test/ruby/test-tools.rb` は `tools/` のシェルスクリプトのうち、root も ATOK X3 も要らない部分のテストです。
- 試す helper は、ツリーでビルドしたもの（`helper-*/`、`build/out/`）、無ければインストール済みのものです。
  使ったものは最初に表示されます。環境変数 `UIM_ATOK_HELPER` と `UIM_ATOK_HELPER_IIIMD` で指定できます。
- `uim-sh` は環境変数 `UIM_SH` で選べます（`UIM_SH=/opt/uim-196/bin/uim-sh` など）。
- 普段のエンジン、設定、学習データには触りません。
- GitHub Actions でも、ATOK X3 の要らないテストをビルドの後に動かします。

## 関連資料

[README](../README.md) ／ [deb パッケージで導入する](deb.md) ／ [helper のプロトコルとソース構成](protocol.md)
