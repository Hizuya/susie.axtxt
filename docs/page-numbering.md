# ページ番号

`[Document]` に次のキーを指定します。既定ではページ番号を表示しません。

| キー | 既定値 | 内容 |
| --- | --- | --- |
| `PageNumberPosition` | `None` | ページ番号の位置。 |
| `PageNumberFormat` | `{page} / {pages}` | ページ番号を表示する1行の書式。 |
| `PageNumberFontSize` | `Auto` | 文字サイズ。`Auto` で本文と同じサイズ。数値の範囲は1～16384ピクセル。 |
| `PageNumberMargin` | `12` | 本文とページ番号欄の間隔。範囲は0～16384ピクセル。 |

数値で指定する `PageNumberFontSize` の単位は、INI と AXTXT の設定画面の両方で px です。Windows 標準のフォント選択ダイアログは本文フォントの設定に使い、サイズを pt で表示します。換算方法は[文字の描画](rendering.md#フォントサイズの単位)を参照してください。

## 位置と書式

| 位置 | 左 | 中央 | 右 |
| --- | --- | --- | --- |
| 上 | `TopLeft` | `TopCenter` | `TopRight` |
| 下 | `BottomLeft` | `BottomCenter` | `BottomRight` |

非表示にする場合は `None` を指定します。`{page}` は1始まりの現在ページ、`{pages}` は総ページ数です。プレースホルダーは大文字・小文字を区別せず、`{PAGE}` や `{Pages}` も使えます。それ以外の文字は書いたとおりに表示します。横幅に収まらない場合は末尾を省略記号で表示します。

```ini
[Document]
PageNumberPosition=BottomCenter
PageNumberFormat=第{page}ページ（全{pages}ページ）
PageNumberFontSize=16
PageNumberMargin=12
```

ページ番号を表示する場合、改ページ時に上下の余白の内側へ、番号1行の高さと指定の間隔を確保します。番号欄の確保によって本文に使える高さが変わるため、総ページ数も変わることがあります。書式の展開と番号文字列の組版は、対象ページを画像にするときに行います。

位置や書式の比較には、[ページ番号の手動テスト](../manual-tests/08-page-numbers/README.md)を使えます。
