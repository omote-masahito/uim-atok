# uim-atok

Debian 13（amd64）の uim から、**ATOK X3 for Linux（2007年版）** を使って日本語を入力できます。
32 ビットの変換エンジンは別プロセスで動くため、64 ビットのアプリからも利用できます。

**ATOK X3 の製品メディアが必要です。**
このリポジトリに ATOK X3 と IIIMF のバイナリは含まれません。
入力中のキーは当時の ATOK が処理します。
導入前に[隔離の範囲と制約](docs/security.md)を確認してください。

[詳細ガイドの目次](#docs) ／ [トラブルシュート](docs/troubleshooting.md) ／ [変更履歴](CHANGELOG.md)

## 最初の変換まで

ここでは、ユーザーごとにエンジンを起動する **direct 方式** で新規にインストールします。
deb で管理する場合は、以下の手順を実行せずに[パッケージのビルド](docs/build.md)と[deb での導入](docs/deb.md)に進んでください。

### 1. 環境を準備する

- Debian 13（amd64）で、対象のアプリから uim を使えるようにします。
- 製品メディアをマウントします。以下ではマウント先を `/media/cdrom` とします。
- ビルド用に約 1 GB の一時領域と、Debian のパッケージをダウンロードできる環境を用意します。

### 2. インストールして uim に登録する

```sh
git clone https://github.com/omote-masahito/uim-atok.git
cd uim-atok
sudo ./tools/install-system.sh /media/cdrom
./tools/install-user.sh
```

`install-system.sh` はシステム全体に必要なファイルを配置します。
最後の `install-user.sh` は ATOK を使うユーザーごとに一般権限で実行してください。

単語登録や ATOK プロパティも使う場合は、システムへの導入時に [`--aux` を指定](docs/aux.md)します。
この場合は製品メディアの IIIMF も必要です。

### 3. 変換を確認する

`uim-pref-gtk3` などで「ATOK」を有効にし、既定の入力方式に指定してからログインし直します。
エディターで「半角/全角」または Shift+Space を押し、`kanji` と入力して Space で変換し、Enter で確定します。

変換できない場合は、リポジトリのルートで次のコマンドを実行します。

```sh
python3 test/helpertest.py -- "Zkanji ."
```

出力に `(commit "感じ")` などがあれば、helper から ATOK までの変換は成功しています。
確定する語は学習状態によって変わります。
成功した場合はアプリの入力方式と uim の登録を、失敗した場合は[エンジンのログ](docs/troubleshooting.md)を確認してください。

## 方式の選び方

| 方式 | エンジンの起動 | 必要なメディア上のファイル |
| --- | --- | --- |
| direct（既定） | ユーザーごとに起動し、最後のアプリが離れて約 30 秒で終了 | ATOK X3 |
| iiimd | システムサービスとして常駐 | ATOK X3 と IIIMF |

**学習データは方式ごとに保存されます。**
切り替え先で学習を引き継ぐには、[移行手順](docs/migration.md)に従ってコピーしてください。
両方で学習した結果を統合することはできません。

<a id="docs"></a>

## 詳細ガイド

コマンドは特に指定がない限り、ソースツリーのルートで実行してください。

| 目的 | 資料 |
| --- | --- |
| 導入する | [手動インストール](docs/install.md) ／ [deb パッケージ](docs/deb.md) ／ [ATOK X3 の更新](docs/updates.md) |
| 環境を変更する | [方式の切り替えと学習データの移行](docs/migration.md) ／ [アンインストール](docs/uninstall.md) |
| 入力を設定する | [キー操作と設定](docs/settings.md) ／ [プロパティ、単語登録、文字パレット](docs/aux.md) |
| 表示を調整する | [ATOK パレット](docs/palette.md) ／ [ATOK 自身の候補窓](docs/windows.md) |
| 問題を調べる | [トラブルシュート](docs/troubleshooting.md) ／ [既知の問題](docs/limitations.md) ／ [セキュリティ](docs/security.md) |
| 開発する | [構成と方式の比較](docs/architecture.md) ／ [ATOK X3 なしでのビルド](docs/build.md) ／ [helper のプロトコルとソース構成](docs/protocol.md) |
| 実装と検証結果を読む | [補助ウィンドウ](docs/aux-internals.md) ／ [パレットの中継](docs/palette-internals.md) |

## 開発記録

[公開後の変更履歴](CHANGELOG.md) ／ [公開前の開発記録](CHANGELOG-pre-release.md)

コードの作成支援と検証に、Anthropic の AI「Claude」を使用しました。

## ライセンス

Copyright (c) 2026 Masahito Omote

本体は uim と同じ BSD 3-Clause ライセンスです。
`helper-direct/iml/` と `helper-direct/include/` に同梱した im-sdk 12.3.91 の IML ライブラリには、Sun Microsystems の MIT/X 系ライセンスが適用されます。
対象ファイルと許諾文は [LICENSE](LICENSE)、変更箇所はソースツリーの `helper-direct/iml/README` を参照してください。

本プロジェクトは株式会社ジャストシステムとは関係のない非公式のものです。
「ATOK」は同社の登録商標です。
