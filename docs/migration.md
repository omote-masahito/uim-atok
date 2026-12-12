# 方式の切り替えと学習データの移行

作業前に両方の辞書をバックアップしてください。
`--data-dir` で保存先を変更した場合は、同じ絶対パスを `UIM_ATOK_DATA` に指定してから移行します。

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

## 関連資料

[README](../README.md) ／ [direct と iiimd の構成と比較](architecture.md) ／ [キー操作と ~/.uim の設定](settings.md)
