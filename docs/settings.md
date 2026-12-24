# キー操作と ~/.uim の設定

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
  ; (define atok-helper-command "…")   ; 別の場所の helper を使うときだけ
  (define atok-tool-keys? #t)             ; Ctrl+F12 などで ATOK のウィンドウを開く
  (define atok-tool-commit-at-once 'gtk)  ; 文字パレットの文字をいつ入れるか
  (define atok-palette? #t)               ; ATOK パレット（ツールバー）を出す
  (define atok-native-windows? #t)        ; ATOK 自身の窓を入力位置に（改造した uim のとき）
  (define atok-gtk-fix 'auto)             ; ATOK 自身の窓の GTK+ 2.15 以降での崩れを直す
  (define atok-palette-window? #t)        ; パレットの窓を出す（#f は ATOK 20.0.3.0 のとき）
  (define atok-status-window? #f)         ; 入力位置に ATOK の状態の窓を出す（ATOK 20.0.3.0 のとき）
  ```
  後半の設定は[単語登録と文字パレット](aux.md)、[ATOK パレット](palette.md)、[候補窓](windows.md)で説明します。
- `atok-helper-args` に入れられるオプション。相手の方式のオプションは無視されます。
  ATOK 自身の窓（`uim-atok-tool`）を `atok.scm` が開くときにも引き継がれます。
  シェルから開くときは `uim-atok-tool property -- --data-dir /path` のように `--` の後に書きます。
  - 両方：
    - `"--no-sandbox"`：サンドボックスを使わない（切り分け用）。
    - `"--require-sandbox"`：起動時に隔離を必須にする。direct で起動済みのエンジンに接続するときの[注意点](security.md)を参照。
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

## 関連資料

[README](../README.md) ／ [プロパティ、単語登録、文字パレット](aux.md) ／ [ATOK パレットの操作と表示設定](palette.md) ／ [ATOK 自身の候補窓を表示する](windows.md)
