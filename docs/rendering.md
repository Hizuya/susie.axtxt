# 文字の描画

## フォント、カラー絵文字、文字色

| キー | 既定値 | 内容 |
| --- | --- | --- |
| `FontFamily` | `Yu Gothic` | 候補のフォントファミリーをカンマ区切りで指定。 |
| `FontSize` | `24` | 本文の文字サイズ。1～16384ピクセル。 |
| `FontWeight` | `400` | 文字の太さ。1～999。400は標準、600はセミボールド、700は太字。 |
| `TextColor` | `#000000` | 文字色。 |
| `BackgroundColor` | `#FFFFFF` | 背景色。 |

色は `#RRGGBB` 形式です。`FontFamily` の候補は先頭から調べ、最初にインストールされているファミリーを使います。すべて見つからなければ Windows のメッセージ用 UI フォントを探し、それも見つからなければシステムのフォント一覧の先頭を使います。

選ばれたファミリーが持たない字形には、DirectWrite のシステムフォールバックを使います。カラー字形を提供するフォントを利用できる環境では、日本語や英数字とカラー絵文字を同じページに描画できます。利用できる字形は Windows とインストール済みフォントによって変わります。

太さを変えると折り返しやページ数が変わることがあります。改ページ時は選んだウェイトで段落を組版します。

Markdown の本文も同じフォントと文字色を使います。見出し、強調、コードの書式とコード背景の決め方は [Markdown の設定](markdown.md#設定)を参照してください。

## フォントサイズの単位

INI の `FontSize` と AXTXT の設定画面のサイズ欄は、ページ画像上のピクセル（px）で指定します。Windows 標準の［フォントを選択…］ダイアログのサイズはポイント（pt）です。AXTXT は 96 DPI を基準に、選んだ pt に `96 / 72` を掛けて整数の px に丸めます。たとえば、ダイアログで選んだ 18 pt は INI の `FontSize=24` に相当します。

## アンチエイリアスとコントラスト

| キー | 既定値 | 内容 |
| --- | --- | --- |
| `RenderingMode` | `Default` | `Default`、`Natural`、`NaturalSymmetric`、`Aliased`。 |
| `EnhancedContrast` | `Auto` | ClearType 用のコントラスト。`Auto` で Windows の既定値を使用。数値は0以上。 |
| `GrayscaleContrast` | `1.5` | グレースケール用のコントラスト。数値は0以上。 |
| `ClearTypeLevel` | `0` | 0はグレースケール。0より大きい値を指定すると RGB ClearType を使用。範囲は0～1。 |
| `Gamma` | `Auto` | `Auto` で Windows の既定値を使用。数値の入力範囲は0より大きく256以下。 |

`RenderingMode=Aliased` の場合はアンチエイリアスを使いません。これらの設定は組版後の描画に使います。数値に小数点を使う場合は `.` で書きます。入力範囲内でも、DirectWrite がパラメーターを受け付けない場合は画像を取り出せません。

```ini
[Document]
FontFamily=Yu Gothic, Meiryo
FontWeight=600
TextColor=#000000
RenderingMode=Natural
GrayscaleContrast=1.8
ClearTypeLevel=0
```

確認用のテキストは[フォントと絵文字の手動テスト](../manual-tests/03-fonts-and-emoji/)にあります。
