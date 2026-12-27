# ビルドとテスト

## MD4C と litehtml を取得する

AXTXT を新しくクローンするときは `git clone --recurse-submodules` を使います。すでにクローン済みの場合は、リポジトリのルートで次を実行します。

```bat
git submodule update --init --recursive
```

AXTXT のソース ZIP からビルドする場合は、[MD4C v0.6.0](https://github.com/mity/md4c/tree/v0.6.0) と [litehtml v0.10](https://github.com/litehtml/litehtml/tree/v0.10) のソースを取得し、それぞれ `src/vendor/md4c/` と `src/vendor/litehtml/` に展開してください。

## VS2026 でビルドする

Visual Studio 2026 Installer で「C++ によるデスクトップ開発」を選び、MSVC の x86/x64 ビルドツールと Windows SDK をインストールします。

リポジトリのルートで通常のコマンドプロンプトを開き、ビルドする版に合わせて次のコマンドを実行します。以下は Professional の既定パスです。x86 と x64 にはそれぞれ新しいプロンプトを使います。

### x86 版

```bat
call "%ProgramFiles%\Microsoft Visual Studio\18\Professional\Common7\Tools\VsDevCmd.bat" -no_logo -host_arch=x64 -arch=x86
cd src
nmake /nologo
```

### x64 版

```bat
call "%ProgramFiles%\Microsoft Visual Studio\18\Professional\Common7\Tools\VsDevCmd.bat" -no_logo -host_arch=x64 -arch=x64
cd src
nmake /nologo ARCH=x64
```

### VS Code からビルドする

VS Code では `AXTXT: Build (VS2026 x86)` または `AXTXT: Build (VS2026 x64)` を使えます。既定は x86 です。[タスク定義](../.vscode/tasks.json)は `vswhere` で Visual Studio 2026 を探し、対象アーキテクチャの環境を初期化します。

### 出力先

| 出力先 | 内容 |
| --- | --- |
| `bin/x86/`、`bin/x64/` | x86 の `axtxt.spi`、x64 の `axtxt.sph`。各フォルダーに `axtxt.ini` も出力します。 |
| `bin/x86-tests/`、`bin/x64-tests/` | 各版のテスト実行ファイル `UnitTests.exe`。 |
| `obj/x86/`、`obj/x64/` | 各版のプラグインの中間ファイル。 |
| `obj/x86-tests/`、`obj/x64-tests/` | 各版のテストのオブジェクトファイル。 |
| `dist/` | x86・x64 の配布 ZIP。 |
| `out/` | 手動確認用の比較画像など。 |

各出力先に `axtxt.ini` がない場合に、ビルドが [src/axtxt.ini](../src/axtxt.ini) をコピーします。既存の INI を引き継ぐ場合は、[形式ごとの拡張子設定](configuration.md#plugin-セクション)を参照してください。MD4C、litehtml、および同梱の Gumbo はプラグインに静的リンクします。x64 版は [TORO 氏の Susie 64bit Plug-in 仕様](https://toroidj.github.io/dlsphapi.html)の ANSI API を使用します。

## 配布 ZIP を作る

各版に対応する VS2026 の開発者コマンドプロンプトで `src/` に移動し、該当するコマンドを実行します。ZIP の作成には `Compress-Archive` が使える Windows PowerShell が必要です。

```bat
nmake /nologo package
nmake /nologo ARCH=x64 package
```

リポジトリの `dist/` 直下に `axtxt-X.X.X-x86.zip` または `axtxt-X.X.X-x64.zip` を出力します。ファイル名にはプラグインのバージョンの先頭3項目を使います。ZIP にはプラグイン本体、[`src/axtxt.ini`](../src/axtxt.ini)、[配布用説明書](axtxt.txt)、`LICENSE` を収録します。litehtml と同梱 Gumbo のライセンスも、それぞれ `LITEHTML-LICENSE` と `GUMBO-LICENSE` として収録します。MD4C のライセンスは `src/vendor/md4c/LICENSE.md` から取得し、ZIP 内では `MD4C-LICENSE.md` とします。

## 自動テスト

各版に対応する開発者コマンドプロンプトで `src/` に移動し、該当するコマンドを実行します。

```bat
nmake /nologo test
nmake /nologo ARCH=x64 test
```

VS Code では `AXTXT: Test (VS2026 x86)` または `AXTXT: Test (VS2026 x64)` を使えます。いずれも次のテストを実行します。

- [C++ ユニットテスト](../tests/UnitTests.cpp)は、文字コード、INI、拡張子、ワイルドカード、設定の再読み込み、ページ境界、縦書き、ルビ、縦中横の折り返し・改ページ、縦書きの `vpal`・`vkna` の切り替え、Markdown の構文解析と改ページ、BMP のヘッダーや出力範囲を検証します。
- [PowerShell スモークテスト](../tests/SmokeTest.ps1)は、各版と同じビット数のプロセスで書庫 API を呼び出し、バージョンリソース、設定の反映、項目情報、BMP の生成、ページ番号、描画設定、カラー絵文字などを検証します。Markdown では、罫線、リンク色、タスクリストの枠、注意枠の縦線、相対パスの画像と代替テキスト、画像の改ページも確認します。HTML では印刷用 CSS、外部 CSS の相対パス、INI による追加 CSS の適用順と読み込めない場合の描画、埋め込み画像と背景画像、文字コード宣言、複数ページの抽出を確認します。

スモークテストは `%TEMP%\AXTXT-smoke-<GUID>` を作業用に使い、終了時に削除します。

### ビルド済みのテストを再実行する

ユニットテストだけを再実行する場合は、リポジトリのルートから次の実行ファイルを直接起動できます。開発者コマンドプロンプトの初期化は不要です。

```bat
.\bin\x86-tests\UnitTests.exe
.\bin\x64-tests\UnitTests.exe
```

プラグインとテスト実行ファイルのビルドだけを行うには、`src/` で `nmake /nologo test-build` を実行します。ビルド済みのプラグインとテスト実行ファイルで、自動テストを両方実行するには `nmake /nologo test-run` を使います。x64 版では対象のコマンドに `ARCH=x64` を指定します。

### runspx でプラグインを確認する

`src/` で次を実行します。必要に応じて対象のプラグインをビルドします。runspx のコンソール出力の取得に Windows 10 バージョン 1809 以降の疑似コンソールを使います。

```bat
nmake /nologo test-runspx
nmake /nologo ARCH=x64 test-runspx
```

初回は [TORO 氏の公式リリース](https://github.com/toroidj/runspx/releases/tag/v1.4)の `runspx14.zip` を取得し、SHA-256 を照合してから `tests/vendor/runspx/1.4/` に展開します。x86・x64 でこのフォルダーを共有します。取得済みの実行ファイルを使う場合は、次のように配置先を指定できます。

```bat
nmake /nologo ARCH=x64 test-runspx RUNSPX_DIR="C:\Tools\runspx"
```

x86 は `runspi.exe`、x64 は `runsph.exe` を使用します。ANSI API での TXT の一覧と全ページ・指定ページの展開、Unicode パスでの相対画像付き Markdown と HTML の展開、API の診断を実行します。通常ファイルは `-t -srcdisk` で診断します。ゼロバイト入力は `-srcmem -tz -ansi` で診断します。runspx 1.4 の Unicode 書庫診断は `-tz` で入力が `NUL` になると異常終了するためです。通常の `nmake test` でのネット接続は不要です。失敗時は表示された `%TEMP%\AXTXT-runspx-<GUID>` に入力とケースごとのログが残ります。

## 対応アプリでの手動テスト

[手動テストの一覧](../manual-tests/README.md)に、用途ごとの入力と確認手順があります。Markdown は基本書式の `10-markdown` から、表、タスクリスト、インライン書式、脚注、注意枠、埋め込み画像の `16-markdown-images` まで機能ごとに確認できます。プレーンテキストでは [縦書き](../manual-tests/20-vertical/README.md)、[青空文庫ルビ](../manual-tests/21-ruby/README.md)、[縦中横](../manual-tests/22-tate-chu-yoko/README.md)を確認できます。設定画面のプレビューは [専用の確認手順](../manual-tests/README.md#設定画面のプレビュー)を参照してください。
