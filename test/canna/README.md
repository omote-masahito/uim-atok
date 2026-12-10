# Canna LE での確認

im-sdk の Canna LE（`leif/canna/CannaLE.c`）を i386 でビルドし、2 つの helper の両方で動かします。
ATOK の LE と違ってソースが読めるので、次のことに使えます。

- LE がふつうどう振る舞うかを知る（README の「Canna LE での確認」の表）。
- direct 方式のエンジンが iiimd と同じ働きをするかを、ATOK と関係なく確かめる。
- 何かおかしいとき、それが ATOK のせいか、こちらのホスト側のせいかを切り分ける。

日常の入力に使うためのものではありません。

## 用意するもの

- im-sdk 12.3.91 のソース。Debian の snapshot にあります
  （<https://snapshot.debian.org/package/im-sdk/> の `im-sdk_12.3.91.orig.tar.gz`。
  中の `iiimf-src-12.3.91-svn2814.tar.bz2` を展開した `iiimf-12.3.91-svn2814/`）。
- i386 の libcanna とヘッダ（`libcanna1g:i386`、`libcanna1g-dev`）。
  確認した環境（Ubuntu 24.04）には i386 版が無かったので、Debian の
  `libcanna1g_3.7p3-20_i386.deb` と `libcanna1g-dev_3.7p3-20_i386.deb` を `dpkg-deb -x` で
  適当な場所に展開して使いました。Debian 13 で `apt install libcanna1g:i386` が通るかは未確認です。
- cannaserver（`canna` パッケージ。amd64 版で構いません）。
- iiimd 方式も入っていること（`install-system.sh --backend both`）。

## ビルドと配置

```sh
# iiimd r3104 は le/<名前>/<名前>.so を探す。csconv-iconv.so の場所は LE に埋め込まれる
INSTALL_DIR=/usr/lib/iiim/le/CannaLE test/canna/build.sh /path/to/iiimf-12.3.91-svn2814 /path/to/canna-i386/usr
sudo cp -r test/canna/out/CannaLE /usr/lib/iiim/le/
# libcanna.so.1 (i386) を動的リンカが見つけられるようにしておく（/usr/lib32 に置く、など）
```

`csconv-iconv.c` は、Canna LE が `dlopen` する im-sdk のコード変換ライブラリ（CSConv）の代わりです。
LE が使う 3 つの関数を iconv で実装しています。CSConv 本体はビルドしていません。

## 動かす

```sh
# 手で
test/helpertest.py --helper /usr/local/libexec/uim-atok-helper-direct \
    --no-sandbox --le /usr/lib/iiim/le/CannaLE/CannaLE.so -- "Zkyouha ."
test/helpertest.py --helper /usr/local/libexec/uim-atok-helper-iiimd --im CannaLE -- "Zkyouha ."

# 2 つの方式の比較
OPT=$(sudo test/canna/reset-canna.sh --options)
test/difftest.py --before-each "sudo test/canna/reset-canna.sh" \
    --a "/usr/local/libexec/uim-atok-helper-iiimd --im CannaLE" \
    --b "/usr/local/libexec/uim-atok-helper-direct $OPT --le /usr/lib/iiim/le/CannaLE/CannaLE.so" \
    --seeds 1 20
sudo test/canna/reset-canna.sh --restore
```

- `--le` と `--im` は、この確認のための helper のオプションです。
- direct 方式は `--no-sandbox` で動かします（`--options` が出す中に入っています）。
  エンジンのサンドボックスは ATOK 用で、`/var/lib/canna` を読むことを許していません。
- `reset-canna.sh` は、Canna の辞書ディレクトリ（`/var/lib/canna/dic`）を最初に呼んだときの状態に戻し、
  cannaserver と iiimd を起動し直します。
  Canna は学習結果をシステム辞書のディレクトリ（`iroha.cld`）にも書くので、
  これをしないと 2 つの方式で候補の順が食い違います。
  最初の呼び出しで `/var/lib/canna/dic.saved-by-difftest` に写しを取り、`--restore` で消します。

## 気を付けること

- **Canna LE は、受け取ったキーコードをすべて stderr に出します。**
  iiimd 方式では iiimd の出力（journal）に、direct 方式では `--le-stderr` を付けたときだけ `engine.log` に入ります。
- **Canna LE は、デスクトップを開くとき、そのユーザーに `setregid`/`setreuid` します。**
  iiimd（ユーザー iiim）の中では失敗し、direct 方式のエンジン（本人）の中では成功します。
  成功した側では、LE が Canna にユーザー名を渡します。
  この経路を通ると、同じプロセスでデスクトップを開き直したとき（最後のコンテキストを free してから new）、
  2 回目以降はローマ字かな変換表が読めなくなりました。iiimd 方式では起きません。
  `d->drop_priv = False` に固定した LE では、direct 方式でも起きませんでした。libcanna の中の原因は調べていません。
  `difftest.py` は helper を毎回起動し直すので、この影響を受けません。
- iiimd の中での Canna のユーザー名は iiim、direct 方式では本人です。ユーザー辞書は別になります。

## 確認した結果（0.3.0）

- 2 つの方式の比較：応答 6,170 個（300 個 × 20 本）で違いは 0 個。
- エンジン、IML ライブラリ、Canna LE のすべてに AddressSanitizer と UBSan を付け、
  helper 3 個から乱数のキーを約 17,800 要求流して、報告は無し。
  IML ライブラリを手を入れる前のもの（`helper-direct/iml/README` の範囲外読み出しが残っているもの）に
  戻しても報告は出ませんでした。
  Canna LE は文字列と装飾情報を IML ライブラリのメモリプール（`iml_new`）に確保します。
  末尾を越えて読んでもプールの中なので、ASan には見えません。
  つまり、この不具合が Canna LE で表に出ないことまでは分かりましたが、出ないことの証明にはなっていません。
