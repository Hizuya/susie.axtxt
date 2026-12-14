# 文字エンコーディング

## 対応形式

| INI に指定する名前 | 説明・別名 |
| --- | --- |
| `UTF-8` | `CP65001`、`65001` も可。BOM 付きと BOM なしに対応。 |
| `UTF-16LE` | `CP1200`、`1200` も可。リトルエンディアン。BOM 付きと BOM なしに対応。 |
| `UTF-16BE` | `CP1201`、`1201` も可。ビッグエンディアン。BOM 付きと BOM なしに対応。 |
| `CP932` | Windows の Shift-JIS 系コードページ。`932`、`Shift-JIS`、`Shift_JIS`、`Windows-31J` も可。 |
| `EUC-JP` | `CP20932`、`20932` も可。JIS X 0212 の補助漢字を含む3バイト形式に対応。 |
| `CP51932` | `51932` も可。CP932 と同じ Unicode 対応で一部の文字を変換する EUC-JP 系のコードページ。 |
| `ISO-2022-JP` | `CP50220`、`50220` も可。 |
| `CP50221` | ISO-2022-JP 系。エスケープシーケンスで半角カナに切り替える形式。`50221` も可。 |
| `CP50222` | ISO-2022-JP 系。SO/SI で半角カナに切り替える形式。`50222` も可。 |

## 自動判定

既定の `Encoding=Auto` では、認識できる BOM を優先します。BOM がない場合は ISO-2022-JP 系の文字集合指定やシフトを調べ、ASCII のみの入力は UTF-8 として扱います。残りは UTF-8、UTF-16LE、UTF-16BE、CP932、EUC-JP のうち、有効に変換できる候補を評価します。`CP51932` は `EncodingPriority` に指定した場合に候補に加わります。

最高点との差が5以内の候補は `EncodingPriority` に指定した順で選びます。短い入力や BOM のないデータには複数の解釈が成り立つため、表示が異なる場合は `Encoding` で個別に指定します。

`EncodingPriority` の既定順は UTF-8、CP932、EUC-JP、ISO-2022-JP、UTF-16LE、UTF-16BE、CP50221、CP50222 です。リストに省略した形式は既定順で末尾に補います。この優先順は候補の評価が近い場合に適用されます。BOM や ISO-2022-JP 系の直接判定が先に使われる場合もあります。

## INI の指定例

両方のキーを、いずれの INI の `[Document]` にも指定できます。`Encoding` と `EncodingPriority` のどちらでも、表の別名を使えます。ファイル名パターンで適用する場合は、フォルダー INI または SPI の INI に書きます。

```ini
[Document]
Encoding=Auto
EncodingPriority=932,CP65001,20932

[Document:旧原稿*.txt]
Encoding=Shift_JIS
```

上位の INI に `Encoding=Auto` を明記すると、下位の INI で固定された文字コードを上書きできます。明示指定と BOM が矛盾した場合や、不正な入力を変換できない場合は、書庫を開けません。UTF-32 の BOM は非対応です。
