# AXTXT

**テキストを、いつもの画像ビューアーでページとして読む。**

AXTXT は、テキスト（`.txt`）、Markdown（`.md`）、HTML（`.html`）をページごとの BMP 画像に変換し、仮想書庫として開く Susie 書庫プラグインです。小説は縦書きとルビ付きで、Markdown 文書は見出しや表などの書式付きで読めます。利用には、Susie 書庫プラグインに対応した画像ビューアーなどのアプリが必要です。

[最新版をダウンロード](https://github.com/hizuya/susie.axtxt/releases/latest)

| 縦書き・ルビ | Markdown |
| :---: | :---: |
| <a href="docs/screenshots/vertical-ruby.png"><img src="docs/screenshots/vertical-ruby.png" width="320" alt="縦書きの小説。漢字の右にルビが付き、11 と 12 は縦中横で表示されています。"></a> | <a href="docs/screenshots/markdown.png"><img src="docs/screenshots/markdown.png" width="320" alt="Markdown で書いた夜散歩のガイド。見出し、表、コードブロックと、駅前から星見台への案内図が表示されています。"></a> |

## 主な機能

- **テキストを自動で改ページ** — テキストを折り返してページに分け、対応ビューアーのページ一覧から読みたいページを開けます。
- **対応する文字コード** — UTF-8、UTF-16LE、UTF-16BE（いずれも BOM 付き・なし）、Shift_JIS（Windows-31J／CP932）、EUC-JP（CP51932 を含む）、ISO-2022-JP（CP50221・CP50222 を含む）を読み込めます。文字コードは自動判定でき、個別に指定することもできます。[文字コードの詳細](docs/encoding.md)
- **縦書きと縦中横** — プレーンテキストを右から左へ列を送る縦書きで表示し、独立した半角２桁の数字は横に並べられます。
- **青空文庫形式のルビ** — `｜銀河《ぎんが》` のような記法に対応し、横書きでは文字の上、縦書きでは右に読みを添えられます。
- **Markdown の書式と画像** — 見出し、表、コード、タスクリスト、脚注、注意枠などを組版します。相対パスで指定したローカル画像もページに埋め込めます。

- **HTML の印刷用スタイルと画像** — HTML を印刷用 CSS で組版します。設定画面の「HTML」タブから初期 CSS と上書き CSS を指定できます。[HTML の表示](docs/html.md)

## 表示のカスタマイズ

フォント、文字サイズ、文字色と背景色、ページの寸法や余白、ページ番号の表示や位置を調整できます。AXTXT 全体に共通の設定を置き、フォルダーやファイルごとに必要な項目を上書きできます。

```text
プラグインフォルダー/
└── axtxt.ini            ← 全体の設定：横書き・文字サイズ 24 px

小説/
├── .axtxt               ← このフォルダーの設定：縦書き
├── 羅生門.txt           → 縦書き・30 px
├── 羅生門.txt.axtxt     ← 羅生門だけの設定：文字サイズ 30 px
└── 鼻.txt               → 縦書き・24 px
```

指定した項目だけを上書きし、省略した項目はフォルダーや全体の設定を引き継ぎます。[設定方法を見る](docs/configuration.md)

## 動作条件

- Windows 10 以降
- 使用する版の Susie 書庫プラグインに対応するアプリ（x86 は `.spi`、x64 は `.sph`）

## 導入手順

[最新版の配布 ZIP](https://github.com/hizuya/susie.axtxt/releases/latest) から、アプリが対応するアーキテクチャの ZIP をダウンロードして展開します。

1. `axtxt.spi`（x86）または `axtxt.sph`（x64）と、`axtxt.ini` を、アプリが Susie プラグインを読み込むフォルダーに置きます。
2. アプリの手順に従い、AXTXT を書庫プラグインとして有効にします。
3. アプリで `.txt`、`.md`、`.html`、`.htm` を書庫として開き、一覧からページを選びます。

対応する文字コード・Markdown 書式、ソースからのビルド方法は[ドキュメント](docs/README.md)を参照してください。

## ライセンス

AXTXT 本体は [MIT License](LICENSE) で公開します。組み込んでいる MD4C のライセンスは[ビルドとテスト](docs/build-and-test.md)を参照してください。
