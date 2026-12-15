# ビルドとテスト

## MD4C を取得する

AXTXT を新しくクローンするときは `git clone --recurse-submodules` を使います。すでにクローン済みの場合は、リポジトリのルートで次を実行します。

```bat
git submodule update --init --recursive
```

親リポジトリが指定する版を `src/vendor/md4c/` に取得します。AXTXT のソース ZIP からビルドする場合は、[MD4C v0.6.0 のソース](https://github.com/mity/md4c/tree/v0.6.0)も取得し、そのルートが `src/vendor/md4c/` になるように展開してください。

## VS2013 x86 でビルドする

Visual Studio 2013 の Visual C++ x86 ツールセットと Windows SDK 8.1 を使います。VS2013 の x86 開発者コマンドプロンプトでリポジトリのルートに移動し、次を実行します。

```bat
cd src
nmake /nologo
```

VS Code では、既定のビルドタスク `AXTXT: Build (VS2013 x86)` を使えます。設定は[タスク定義](../.vscode/tasks.json)にあります。

| 出力先 | 内容 |
| --- | --- |
| `bin/` | `axtxt.spi`、実行時に使う `axtxt.ini`、配布に同梱する `MD4C-LICENSE.md`。 |
| `obj/` | コンパイル・リンクの中間ファイルと、`obj/tests/` のテスト実行ファイル。 |
| `out/` | 配布 ZIP と手動確認用の比較画像など。 |

`bin/axtxt.ini` がない場合に、ビルドが [src/axtxt.ini](../src/axtxt.ini) をコピーします。既存の INI を引き継ぐ場合は、`[Plugin]` の `Extensions` に `md` を追加すると Markdown を開けます。MD4C は SPI に静的リンクし、配布用のライセンスは `bin/MD4C-LICENSE.md` にコピーします。

## 配布 ZIP を作る

VS2013 の x86 開発者コマンドプロンプトで `src/` に移動し、次を実行します。ZIP の作成には `Compress-Archive` が使える Windows PowerShell が必要です。

```bat
nmake /nologo package
```

リポジトリの `out/` に、`axtxt-X.X.X-x86.zip` という名前で出力します。ファイル名には SPI のバージョンの先頭3項目を使います。ZIP には `axtxt.spi`、[既定の `axtxt.ini`](../src/axtxt.ini)、[配布用説明書](axtxt.txt)、`LICENSE`、`MD4C-LICENSE.md` を入れます。

## 自動テスト

`src/` を作業ディレクトリとして次を実行します。

```bat
nmake /nologo test
```

VS Code のタスク名は `AXTXT: Test (VS2013 x86)` です。どちらも次のテストを実行します。

- [C++ ユニットテスト](../tests/UnitTests.cpp)は、文字コード、INI、拡張子、ワイルドカード、設定の再読み込み、ページ境界、縦書き、ルビ、縦中横の折り返し・改ページ、縦書きの `vpal`・`vkna` の切り替え、Markdown の構文解析と改ページ、BMP のヘッダーや出力範囲を検証します。
- [PowerShell スモークテスト](../tests/SmokeTest.ps1)は、ビルドした SPI の書庫 API を呼び出し、バージョンリソース、設定の反映、項目情報、BMP の生成、ページ番号、描画設定、カラー絵文字などを検証します。Markdown では、罫線、リンク色、タスクリストの枠、注意枠の縦線、相対パスの画像と代替テキスト、画像の改ページも確認します。

## 対応アプリでの手動テスト

[手動テストの一覧](../manual-tests/README.md)に、用途ごとの入力と確認手順があります。Markdown は基本書式の `10-markdown` から、表、タスクリスト、インライン書式、脚注、注意枠、埋め込み画像の `16-markdown-images` まで機能ごとに確認できます。プレーンテキストでは [縦書き](../manual-tests/20-vertical/README.md)、[青空文庫ルビ](../manual-tests/21-ruby/README.md)、[縦中横](../manual-tests/22-tate-chu-yoko/README.md)を確認できます。設定画面のプレビューは [専用の確認手順](../manual-tests/README.md#設定画面のプレビュー)を参照してください。
