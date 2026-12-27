# HTML の改ページ

| ファイル | 確認すること |
| --- | --- |
| [01-line-at-page-break.html](01-line-at-page-break.html) | 1ページ目の右側に背景画像、2ページ目に青い「█ 境界 █」が出ます。青い文字や四角の上端だけが1ページ目に残らないことを確認します。 |
| [02-table-across-pages.html](02-table-across-pages.html) | 表は複数ページに続きます。青い番号 01〜12 に抜けや重複がなく、番号や折り返した日本語の上下がページ境界で切れないことを確認します。 |

添付のファイル別 INI でページの高さを小さくしています。CSS による明示的なページ区切りは使っていません。比較の着眼点は [WPT の CSS Fragmentation テスト](https://wpt.live/css/css-break/) を参考にしています。
