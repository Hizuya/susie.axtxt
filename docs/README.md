# AXTXT の仕様

AXTXT は、テキストファイルをページごとの BMP が入った書庫として開く Susie 書庫プラグインです。Windows 10 以降で、x86（`.spi`）または x64（`.sph`）の Susie 書庫プラグインに対応するアプリで使えます。ビルドには Visual Studio 2026 の C++ ビルドツールを使います。描画には DirectWrite、Direct2D、WIC を使います。

プレーンテキストに加え、Markdown（`.md`）と [HTML](html.md) をページ画像として表示できます。対応拡張子は [形式ごとのプラグイン設定](configuration.md#plugin-セクション)で指定できます。

プレーンテキストでは書字方向と折り返し方式を指定でき、横書きと縦書きの両方で青空文庫形式のルビを表示できます。縦書きでは独立した半角数字2桁を自動で縦中横にできます。 [ページ分割と縦中横](pagination.md)・[青空文庫形式のルビ](rendering.md#青空文庫形式のルビ)

Markdown の表、タスクリスト、取り消し線、自動リンク、脚注、GitHub の注意枠と、相対パスで指定した画像の埋め込みに対応しています。[Markdown の表示](markdown.md)で書式や対応形式を確認できます。

| 知りたいこと | 文書 |
| --- | --- |
| 対応アプリへの導入、書庫の項目、画像の生成とキャッシュ | [書庫としての動作](archive.md) |
| 設定画面とプレビュー、3種類の INI、設定の優先順 | [設定ファイル](configuration.md) |
| 自動判定と文字コードの手動指定 | [文字エンコーディング](encoding.md) |
| 用紙サイズ、折り返し、改ページ | [ページ分割](pagination.md) |
| Markdown の対応書式と表示 | [Markdown](markdown.md) |
| フォント、カラー絵文字、文字色と描画パラメーター | [文字の描画](rendering.md) |
| ページ番号の位置、書式、文字サイズ | [ページ番号](page-numbering.md) |
| x86・x64 のビルド、テスト、配布 ZIP | [ビルドとテスト](build-and-test.md) |
| Git、VS Code、ソースコメント | [開発環境](development.md) |
