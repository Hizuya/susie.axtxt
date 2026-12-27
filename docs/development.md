# 開発環境

## Git

- ソースとテスト、配布用 INI、共有する VS Code の設定を追跡します。`bin/`、`obj/`、`out/`、`dist/` は生成物のため [.gitignore](../.gitignore) で除外しています。
- [.gitattributes](../.gitattributes) で、手動テストの入力を改行変換対象外にしています。混在改行、BOM の有無、各文字コードの入力をバイト単位で保存するためです。
- ソース、配布用 INI、Makefile などの作業ツリーでの改行は CRLF に揃えています。`src/axtxt.rc` は UTF-16LE の BOM と改行を含め、バイト単位で保持します。`.vscode/` の JSON は LF です。

## VS Code とソースの保存形式

| 設定 | 内容 |
| --- | --- |
| [エディター設定](../.vscode/settings.json) | C/C++ と PowerShell は UTF-8 BOM 付き、Makefile は Shift-JIS 系の設定とタブ入力。 |
| [C/C++ IntelliSense 設定](../.vscode/c_cpp_properties.json) | `Win32` と `x64` を選択可能。MSVC と Windows SDK の場所は C/C++ 拡張機能が検出。 |
| [タスク定義](../.vscode/tasks.json) | `vswhere` で VS2026 を探し、x86 または x64 環境を初期化して `src/` で NMAKE を実行。 |

`src/Makefile` は CP932 で保存します。各レシピの先頭にはタブを使います。手動テストの入力を編集するときは、そのファイルの文字コード、BOM、改行を確認して保存します。

## 表示文字列

設定画面、プレビュー、バージョン情報の表示文字列は [axtxt.rc](../src/axtxt.rc) に置きます。文字列を追加するときは [resource.h](../src/resource.h) で ID を定義し、既定の日本語リソースに追加します。

## プレビューの内蔵サンプル

[preview-rashomon.txt](../src/preview-rashomon.txt) は、青空文庫がルビ付きで配布する[『羅生門』](https://www.aozora.gr.jp/cards/000879/card127.html)の `127_ruby_150.zip` の `rashomon.txt` です。Shift_JIS の文字コード、改行、注記を含め、解凍した TXT のバイト列をそのまま保持しています。[axtxt.rc](../src/axtxt.rc) が `IDR_AXTXT_PREVIEW_TEXT`（107）の `RCDATA` として取り込みます。ビルド時に `axtxt.spi` に組み込まれ、プレビューは SPI 内のリソースを直接読み込みます。プレビューはこのリソースを CP932 でデコードします。底本や入力・校正の情報は配布 TXT の末尾に含まれます。

## MD4C

[公式 MD4C リポジトリ](https://github.com/mity/md4c)を `src/vendor/md4c/` に Git サブモジュールとして配置し、タグ `v0.6.0` のコミットに固定しています。取得先は [.gitmodules](../.gitmodules) に記録し、AXTXT はサブモジュールのコミットを管理します。取得方法は [ビルド手順](build-and-test.md#md4c-と-litehtml-を取得する)を参照してください。MD4C を更新する際は対象タグのコミットをチェックアウトし、AXTXT でビルドとテストを行ってからサブモジュールの参照をステージします。

NMAKE は MD4C を C11、AXTXT とユニットテストを C++17 としてコンパイルします。`MD4C_USE_UTF16` はパーサーと AXTXT の呼び出し側で定義します。MD4C と文字参照テーブルは `/W3 /WX`、AXTXT は `/W4 /WX` でビルドします。

## litehtml

[litehtml v0.10](https://github.com/litehtml/litehtml/releases/tag/v0.10) を src/vendor/litehtml/ の Git サブモジュールに固定しています。NMAKE は公式 CMake のソース一覧を基に litehtml と同梱の Gumbo を静的リンクします。更新時には `src/litehtml.mak` のソース一覧も見直します。設定された初期 CSS は組み込みスタイルと同じ段階で登録します。上書き CSS は `HtmlRoot` が HTML 側のスタイルシート登録後に追加します。litehtml を更新するときは、これらの適用順と初期 CSS の `@media print` が保たれることをスモークテストで確認します。

## C++ のドキュメントコメント

型、関数、メソッド、グローバル変数の説明は、日本語の Visual C++ XML ドキュメントコメントで記述します。共有関数はヘッダーの宣言側、実装ファイル内の関数や変数は定義の直前に置きます。

`<summary>`、`<remarks>`、`<returns>` は、開始タグ、本文、終了タグをそれぞれ別の行にします。`<param>` は1行で記述できます。処理途中の補足は `//` を使います。実例は[共通ヘッダー](../src/common.h)にあります。
