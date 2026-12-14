# Markdown の画像埋め込み

対応アプリで対象の Markdown ファイルを開きます。

| ファイル | 確認すること |
| --- | --- |
| [01-relative-paths.md](01-relative-paths.md) | 同じフォルダー、子フォルダー、空白・日本語入りのファイル名、参照形式が表示されます。 |
| [relative/01-parent-path.md](relative/01-parent-path.md) | `..` と `.` を使った参照が表示されます。 |
| [02-links.md](02-links.md) | 下記のリンクを作ると、ジャンクション内とファイル・ディレクトリのシンボリックリンク経由で画像を表示します。リンク先がディレクトリそのものの場合は代替テキストを表示します。 |
| [03-alt-text.md](03-alt-text.md) | 正常な画像を表示し、画像が存在しない場合、PNG として読めない場合、ディレクトリを指定した場合はそれぞれの代替テキストを表示します。 |
| [04-scaling-and-pagination.md](04-scaling-and-pagination.md) | 付属のファイル別 INI で、横長・縦長画像の縮小と改ページを確認します。 |
| [05-image-formats.md](05-image-formats.md) | PNG・JPEG・BMP・GIF・TIFF・ICO の見本をまとめて表示します。形式名と対応する色、ICO の角の透明部分を確認します。 |

## ジャンクションとシンボリックリンクの準備

このフォルダーをカレントディレクトリにして、コマンドプロンプトで次を実行します。リンクがすでにある場合は該当するコマンドを省略できます。シンボリックリンクの作成に権限が必要と表示された場合は、作成権限のあるコマンドプロンプトで実行してください。作成後は 対応アプリで `02-links.md` を開き直します。 [Microsoft の mklink リファレンス](https://learn.microsoft.com/ja-jp/windows-server/administration/windows-commands/mklink)

```bat
mklink /J junction-assets "%CD%\assets"
mklink linked-marker.png marker.png
mklink /D linked-assets assets
```

確認後にリンクを片付ける場合は、同じフォルダーで次を実行します。

```bat
rmdir junction-assets
del linked-marker.png
rmdir linked-assets
```

## 縮小と改ページ

`04-scaling-and-pagination.md.axtxt` は 720×440 px のページを使い、下中央にページ番号を表示します。AXTXT のファイル別 INI 拡張子が既定の `.axtxt` なら、この設定で開けます。横長画像は左右の端、縦長画像は上下の端を同じページで確認できます。中央の白い円が円のまま表示されることと、本文の A01〜A06 がページをまたいでも順に現れることを確認します。
