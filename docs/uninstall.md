# アンインストール

## deb パッケージを削除する

```sh
sudo apt purge uim-atok uim-atok-direct uim-atok-iiimd uim-atok-aux
sudo apt purge atokx3 atokx3-gui atokx3-iiimf-client atokx3-iiimf-server atokx3-installer  # ローカルのリポジトリも消える
sudo apt autoremove                       # libpangox、GTK+ 2 の i386 版など

```

## 手動で導入したファイルを削除する

```sh
uim-module-manager --unregister atok --path ~/.uim.d/plugin; rm ~/.uim.d/plugin/atok.scm
pkill -u "$(id -u)" -f 'uim-atok-helper-direct --engine'
sudo rm -f /usr/local/libexec/uim-atok-helper* /usr/local/libexec/uim-atok-aux /usr/local/bin/uim-atok-tool
sudo rm -rf /usr/local/share/uim-atok /usr/local/share/doc/uim-atok /usr/local/lib/uim-atok
sudo rm -rf /usr/local/share/gnome-shell/extensions/uim-atok@omote-masahito.github.io

sudo apt-get remove libpangox-1.0-0:i386  # --aux で入れたとき。GTK+ 2 などは apt autoremove で
```

## 手動で導入した iiimd を停止して外す

```sh
sudo systemctl disable --now iiimd-atok; sudo rm /etc/systemd/system/iiimd-atok.service
sudo rm -f /usr/local/libexec/uim-atok-helper-iiimd
```

## 手動で導入した ATOK X3 と IIIMF を削除する

両方式とも使わなくなった場合に限り実行します。
deb 版への移行後は実行しないでください。

```sh
sudo xargs -d '\n' -a /var/lib/uim-atok/manifest rm -f
```

## 学習データも削除する場合

通常のアンインストールでは、学習データを残せます。
以下の操作は元に戻せません。
特に `/var/lib/iiim` には他のユーザーの辞書も含まれるため、全員のデータを退避し、ほかのソフトが使っていないことを確認してください。

```sh
# direct の既定の保存先（現在のユーザーのみ）
rm -rf ~/.local/share/uim-atok
```

```sh
# iiimd のサービスアカウントとデータ（全ユーザー）
sudo deluser iiim && sudo rm -rf /var/lib/iiim
```

## 関連資料

[README](../README.md) ／ [方式の切り替えと学習データの移行](migration.md) ／ [deb パッケージで導入する](deb.md)
