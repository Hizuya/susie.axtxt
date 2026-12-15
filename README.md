# AXTXT

AXTXT は、テキスト（`.txt`）や Markdown（`.md`）を、ページごとの BMP 画像が入った仮想書庫として開く Susie 書庫プラグインです。文字や用紙のサイズ、余白、ページ番号などを設定できます。プレーンテキストは縦書き、縦中横、青空文庫形式のルビにも対応しています。

## 動作条件

- Windows 10 以降
- x86（32 ビット）の Susie 書庫プラグインを読み込めるアプリ

## 導入手順

[最新版の配布 ZIP](https://github.com/hizuya/susie.axtxt/releases/latest) をダウンロードして展開します。

1. `axtxt.spi` と `axtxt.ini` を、アプリが Susie プラグインを読み込むフォルダーに置きます。
2. アプリの手順に従い、AXTXT を書庫プラグインとして有効にします。
3. アプリで `.txt` または `.md` を書庫として開き、一覧からページを選びます。

設定、対応する文字コード・Markdown 書式、ソースからのビルド方法は[ドキュメント](docs/README.md)を参照してください。

## ライセンス

AXTXT 本体は [MIT License](LICENSE) で公開します。組み込んでいる MD4C のライセンスは[ビルドとテスト](docs/build-and-test.md)を参照してください。
