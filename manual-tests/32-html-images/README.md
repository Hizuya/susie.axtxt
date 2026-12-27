# HTML の画像寸法と代替テキスト

| ファイル | 確認すること |
| --- | --- |
| [01-image-sizing.html](01-image-sizing.html) | A は元寸法の 96×48、B・C・D はいずれも 72×36、E は CSS が指定した 60×30 ピクセルです。C・D は 40px の枠からはみ出します。ピクセル数を測るときは、抽出した BMP を等倍で確認します。 |
| [02-tall-image.html](02-tall-image.html) | 幅80、高さ260px の画像が複数ページに続きます。水色、緑、黄、赤、青の帯はそれぞれ52px で、ページを順に追うと帯や目盛りに抜けがありません。 |
| [03-image-fallback.html](03-image-fallback.html) | A は画像が表示され、B・C は日本語の代替テキストが表示されます。 |

寸法を指定した画像と基準画像を見比べる構成は [WPT の Flexbox 画像寸法テスト](https://wpt.live/css/css-flexbox/image-as-flexitem-size-001.html) と [litehtml 公式の描画テスト](https://github.com/litehtml/litehtml-tests#percentage-max-width-image-regressions) を参考にしています。
