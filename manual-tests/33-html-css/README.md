# HTML の印刷用 CSS とローカル参照

| ファイル | 確認すること |
| --- | --- |
| [01-print-media.html](01-print-media.html) | AXTXT では「印刷用の本文」が表示され、「画面用メニュー」が消えます。添付の設定では本文幅348pxなので、下の欄が深緑です。通常のブラウザー表示では「画面用メニュー」が表示されます。 |
| [02-local-stylesheets.html](02-local-stylesheets.html) | 外部 CSS と、その CSS が印刷メディアで読み込む CSS を確認します。A は緑の帯、B は右に画像がある薄い茶色の帯、C は薄い灰色の帯です。B の画像は入れ子の CSS ファイルからの相対パスです。C の赤を指定した CSS には、パス区切りをエスケープした無効な参照を使っています。 |

[WPT のメディアクエリーテスト](https://wpt.live/css/mediaqueries/) と [メディア条件付き @import のテスト](https://wpt.live/css/css-cascade/import-conditional-001.html) を参考にしています。
