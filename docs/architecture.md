# direct と iiimd の構成と比較

ATOK X3 for Linux の変換エンジン（i386、IIIMF Language Engine）を、
今の amd64 環境の uim から使うためのブリッジです。
（ATOK 自身のウィンドウの中で日本語を入力するときだけは、uim-xim を使います。[ATOK のプロパティと単語登録](aux.md)）。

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
| 隔離（Landlock） | エンジン。データとランタイムのディレクトリに書ける | helper。iiimd 側はユニットの hardening |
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

## 関連資料

[README](../README.md) ／ [方式の切り替えと学習データの移行](migration.md) ／ [helper のプロトコルとソース構成](protocol.md)
