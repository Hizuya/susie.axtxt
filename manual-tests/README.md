# AXTXT の手動テスト

[導入手順](../docs/archive.md#対応アプリに導入する)に従い、対応アプリで各フォルダーの TXT または Markdown を書庫として開きます。操作の基準は配布用の既定 INI です。設定を変える項目では、SPI と同じフォルダーの同名 INI を編集し、対象書庫を開き直します。拡張子を変更した場合は [設定の反映方法](../docs/configuration.md#plugin-セクション)を参照してください。

| フォルダー | 確認すること |
| --- | --- |
| [01-encodings](01-encodings/) | 01-utf8.txt から 09-iso-2022-jp.txt は同じ日本語です。半角カナは 10-kana-utf8.txt、漢字だけの BOM なし UTF-16 は 13-han-utf8.txt と表示を比較します。 |
| [02-pagination](02-pagination/) | 改行と空行が保持され、長い日本語や英単語が右余白の手前で折り返されることを確認します。複数ページの文書は番号の順に読み、行がページ境界で欠落・重複しないか確認します。空ファイルは背景だけの1ページです。 |
| [03-fonts-and-emoji](03-fonts-and-emoji/) | 同じファイルを FontWeight=400 と 700、RenderingMode=Natural と Aliased などで比較します。カラー絵文字は、ファイル別 INI で Segoe UI Emoji を指定済みの 02-emoji.txt で確認します。03-mixed-text-and-emoji.txt は、同じページで日本語とカラー絵文字が表示されることを、追加の INI 指定なしで確認します。 |
| [04-encoding-rules](04-encoding-rules/) | 隠し属性付きの .axtxt を使います。01-原稿1.txt は、ファイル別 INI のウェイト700とフォルダー INI の UTF-16BE が適用され、「天地」と表示されます。02-原稿2.txt は EUC-JP、03-原稿12.txt は CP932 です。パターンに一致しない 04-auto-utf8.txt は自動判定で開きます。 |
| [05-extensions](05-extensions/) | SPI の INI の [Plugin] にある既定の Extensions=txt,md で 01-control.txt を開きます。Extensions=txt,md,log に変更して再起動すると、同内容の 02-additional.log も開きます。03-excluded.data はこの設定では対象外です。 |
| [06-timestamps](06-timestamps/) | 書庫内のすべての BMP の更新日時が、その TXT の更新日時と一致することを確認します。作成時に設定した日時は 01-document-a.txt が 2025-01-15 03:04:05、02-document-b.txt が 2025-06-20 14:06:07（日本時間）です。コピー等で元ファイルの更新日時が変わった場合は、手元の TXT の日時と比較します。 |
| [08-page-numbers](08-page-numbers/) | ファイル別 INI で、番号の位置6か所、非表示、書式、文字サイズ、本文との間隔を比較します。 |
| [10-markdown](10-markdown/) | 01-formatting.md で見出し、文字の装飾、リスト、引用、コード、絵文字を確認します。02-pagination.md ではコードブロックの行番号 01～75 がページ境界で欠落・重複しないか確認します。 03-list-wrapping.md では箇条書きの折り返しと字下げを確認します。 |
| [11-markdown-tables](11-markdown-tables/) | [表の基本](11-markdown-tables/01-alignment.md)で罫線、列揃え、セル内の書式を確認します。[表の改ページ](11-markdown-tables/02-pagination.md)では行 01～19 と、行 08 の長いセルにある A01～A24 を順に追います。 |
| [12-markdown-task-lists](12-markdown-task-lists/) | [タスクリスト](12-markdown-task-lists/01-task-lists.md)でチェックの有無、入れ子、番号付き項目、通常のリストとの違いを確認します。 |
| [13-markdown-inline](13-markdown-inline/) | [取り消し線](13-markdown-inline/01-strikethrough.md)で太字や斜体との組み合わせを確認し、[自動リンク](13-markdown-inline/02-autolinks.md)で括弧や句読点を除いたアドレスに下線が付くことを確認します。 |
| [14-markdown-footnotes](14-markdown-footnotes/) | [脚注の参照順](14-markdown-footnotes/01-references.md)で定義順と参照順の違い、同じ脚注の再参照を確認します。[脚注の改ページ](14-markdown-footnotes/02-pagination.md)では脚注 1 の B01～B20 が連続し、直後に脚注 2 が出ることを確認します。 |
| [15-markdown-alerts](15-markdown-alerts/) | [注意枠](15-markdown-alerts/01-alert-types.md)で5種類の見出し、左線、枠内の書式と箇条書き、通常の引用との違いを確認します。 |
| [16-markdown-images](16-markdown-images/README.md) | 相対パス、ジャンクションとシンボリックリンク、読み込めない場合の代替テキスト、横長・縦長画像の縮小と改ページを確認します。リンクを作る手順も掲載しています。 |

表と脚注の `02-pagination.md` には、本文領域を小さくして下中央にページ番号を出す `.md.axtxt` を添えています。ファイル別 INI の拡張子が既定の `.axtxt` なら、この設定で開けます。各ページの末尾と次ページの先頭を見比べ、確認用の番号に抜けや重複がないか確認します。番号を区切る位置は使用フォントによって変わります。

描画設定を比較するときは [同じ TXT](03-fonts-and-emoji/04-comparison.txt) を AXTXT で開き、設定を変えて見比べます。

## 設定画面のプレビュー

1. アプリから AXTXT の設定画面を開き、「本文」タブで背景色を、「ページ番号」タブでページ番号を変更し、［OK］を押す前に［プレビュー…］を開きます。『羅生門』に両方の変更が反映されることを確認します。
2. ［次のページ］と［前のページ］を使い、画像とページ番号が切り替わることを確認します。倍率を200%に変え、タイトルとスクロールの動作を確認します。
3. 倍率を［ページ全体］にして右下のグリップをドラッグしてウィンドウのサイズを変更し、ページ全体が収まり、タイトルの倍率が変わることを確認します。
4. プレビューの位置、サイズ、倍率、ページを変えてから閉じ、同じ設定で開き直して4項目が復元されることを確認します。
5. 数ページ進んだ状態で閉じ、設定画面で用紙を広げて開き直します。前回のページ番号が総ページ数を超える場合は、最後のページが表示されることを確認します。
6. 『羅生門』のリンクを押すと青空文庫の図書カードが開きます。プレビューを閉じたあと、設定画面に入力が残っていることを確認し、［キャンセル］で終了します。INI が更新されていないことを確認します。

tests には自動テスト用のソースを置きます。
