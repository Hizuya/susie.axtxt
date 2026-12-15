#pragma once

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <dwrite.h>
#include <memory>
#include <string>
#include <vector>

namespace axtxt {

/// <summary>
/// レイアウト処理と Susie の公開関数で共通して使う戻り値。
/// </summary>
enum Result {
    Success = 0, Cancelled = 1, Unsupported = 2, InvalidData = 3,
    OutOfMemory = 4, ReadError = 6, InternalError = 8
};

/// <summary>
/// 文書の読み込みで扱う文字コード。
/// </summary>
enum Encoding {
    Auto, Utf8, Utf16Le, Utf16Be, Cp932, EucJp, Iso2022Jp, Iso2022JpKana,
    Iso2022JpShiftKana, Cp51932, InvalidEncoding
};

/// <summary>
/// ページの余白内でのページ番号の配置。
/// </summary>
enum class PageNumberPosition {
    None, TopLeft, TopCenter, TopRight, BottomLeft, BottomCenter, BottomRight
};

/// <summary>
/// 3段階の INI を解決した後の、文書に適用する設定。
/// </summary>
struct Settings {
    /// <summary>
    /// いずれの INI にもキーがない場合に使う組み込みの既定値を設定する。
    /// </summary>
    Settings();
    std::vector<std::wstring> fonts;
    std::vector<Encoding> priority;
    Encoding encoding;
    int width, height, left, top, right, bottom, fontSize, fontWeight, lineSpacing;
    bool vertical, tateChuYoko, disableVpal, disableVkna, aozoraRuby, characterWrap;
    int rubySizePercent;
    DWORD textColor, backgroundColor;
    DWRITE_RENDERING_MODE renderingMode;
    float enhancedContrast, grayscaleContrast, clearTypeLevel, gamma;
    std::wstring pageNumberFormat;
    PageNumberPosition pageNumberPosition;
    int pageNumberFontSize, pageNumberMargin;
};

/// <summary>
/// プレーンテキストの段落の開始位置、または Markdown ブロックの番号と、その中の表示行。
/// </summary>
struct Cursor {
    UINT32 paragraph;
    UINT32 line;
};

/// <summary>
/// Markdown の表示ブロックの種類。
/// </summary>
enum class MarkdownBlockType { Paragraph, Heading, Code, Rule, Blank, TableRow };

/// <summary>
/// 同じ文字範囲に重ねられる Markdown のインライン書式。
/// </summary>
enum MarkdownStyle {
    MarkdownBold = 1, MarkdownItalic = 2, MarkdownMonospace = 4, MarkdownLink = 8,
    MarkdownStrikethrough = 16
};

/// <summary>
/// ブロック内の UTF-16 文字範囲と書式。
/// </summary>
struct MarkdownSpan {
    DWRITE_TEXT_RANGE range;
    unsigned style;
};

/// <summary>
/// 書庫一覧と各ページの描画で共有する、乗算済み BGRA の画像データ。
/// </summary>
struct MarkdownBitmap {
    UINT width, height;
    std::vector<BYTE> pixels;
};

/// <summary>
/// インライン画像の文字位置とデコード済みの画像。
/// </summary>
struct MarkdownImage {
    UINT32 position;
    std::shared_ptr<const MarkdownBitmap> bitmap;
};

/// <summary>
/// Markdown ブロックまたは表のセルに含まれる文字列と書式。
/// </summary>
struct MarkdownText {
    std::wstring text;
    std::vector<MarkdownSpan> spans;
    std::vector<MarkdownImage> images;
};

/// <summary>
/// 表のセルと、区切り行で指定された文字揃え。
/// </summary>
struct MarkdownCell : MarkdownText {
    DWRITE_TEXT_ALIGNMENT alignment = DWRITE_TEXT_ALIGNMENT_LEADING;
};

/// <summary>
/// リスト項目のチェック欄の状態。
/// </summary>
enum class MarkdownTask { None, Unchecked, Checked };

/// <summary>
/// 一つの注意枠を識別し、その縦線を引用のどの階層に描くかを示す。
/// </summary>
struct MarkdownAdmonition {
    unsigned id, depth;
};

/// <summary>
/// 描画に使う Markdown ブロックとインデント。表は行ごとにセルを保持する。
/// </summary>
struct MarkdownBlock : MarkdownText {
    MarkdownBlockType type = MarkdownBlockType::Paragraph;
    unsigned heading = 0, listDepth = 0, quoteDepth = 0, blankLines = 0;
    bool tableHeader = false;
    MarkdownTask task = MarkdownTask::None;
    std::wstring marker;
    std::vector<MarkdownCell> cells;
    std::vector<MarkdownAdmonition> admonitions;
};

/// <summary>
/// ルビに対応する親文字の開始位置と長さ（UTF-16 コード単位）、および読み。位置は Document::rubyText を基準にする。
/// </summary>
struct RubySpan {
    UINT32 start, length;
    std::wstring reading;
};

/// <summary>
/// Susie の呼び出し側に渡した後は変更しない文書データ。
/// </summary>
struct Document {
    Settings settings;
    std::wstring text, sourcePath;
    bool markdown = false;
    // 解析済みの表示用本文とルビの範囲。元の本文は text に保持する。
    std::wstring rubyText;
    std::vector<RubySpan> ruby;
    unsigned markdownListDepth = 0;
    unsigned markdownQuoteDepth = 0;
    std::vector<MarkdownBlock> markdownBlocks;
    std::wstring font;
    std::vector<Cursor> boundaries;
    DWORD timestamp;
};

/// <summary>
/// デコード済みの本文を Markdown として解析し、表示ブロックを格納する。
/// </summary>
/// <param name="document">デコードと改行の正規化が済んだ文書。成功時に表示ブロックとリストの深さを更新する。</param>
/// <returns>
/// 成功時は Success、パーサーまたはコールバックの失敗時は対応するエラー。
/// </returns>
Result ParseMarkdown(Document& document);

/// <summary>
/// 画像を読み取り専用で開き、検査済みのハンドルから先頭フレームをデコードする。
/// </summary>
/// <param name="path">文書の位置を基準に解決したファイルのパス。</param>
/// <param name="settings">画像の最大寸法を決めるページ設定。</param>
/// <param name="remaining">文書に追加できる画素データのバイト数。</param>
/// <returns>デコードした画像。通常の画像ファイルとして読めない場合は空。</returns>
std::shared_ptr<const MarkdownBitmap> LoadMarkdownImage(const std::wstring& path, const Settings& settings,
                                                        size_t remaining);

/// <summary>
/// サイズ上限以内のファイルを読み、未存在かどうかと、必要なら更新日時も返す。
/// </summary>
/// <param name="path">読み込むファイルのパス。</param>
/// <param name="bytes">読み込んだバイト列の格納先。</param>
/// <param name="missing">ファイルまたは親フォルダーが存在しなかったかを受け取る。</param>
/// <param name="lastWrite">更新日時の格納先。不要な場合は NULL。</param>
/// <returns>
/// 成功時は Success、読み込みに失敗した場合は ReadError、サイズが上限を超える場合は InvalidData。
/// </returns>
/// <remarks>
/// 更新日時を取得できない場合は、lastWrite の指す値にゼロを設定する。
/// </remarks>
Result ReadBytes(const std::wstring& path, std::vector<char>& bytes, bool& missing,
                 FILETIME* lastWrite = NULL);
/// <summary>
/// BOM の有無を問わず、INI を UTF-8 で読み取る。
/// </summary>
/// <param name="bytes">変換前のバイト列。</param>
/// <param name="text">変換後の UTF-16 文字列の格納先。</param>
/// <returns>
/// 有効な UTF-8 テキストなら true。UTF-8 以外の BOM や不正な入力なら false。
/// </returns>
bool DecodeUtf8(const std::vector<char>& bytes, std::wstring& text);
/// <summary>
/// 文書の文字コードを変換し、段落区切りを統一する。
/// </summary>
/// <param name="bytes">変換前のバイト列。</param>
/// <param name="encoding">使用する文字コード。自動判定する場合は Auto。</param>
/// <param name="priority">自動判定で評価が近い候補の優先順。</param>
/// <param name="text">変換後の UTF-16 本文の格納先。</param>
/// <returns>
/// 変換に成功した場合は true。
/// </returns>
/// <remarks>
/// BOM と明示指定が矛盾する場合は失敗する。変換に成功すると CRLF と CR を LF に統一する。
/// </remarks>
bool DecodeText(const std::vector<char>& bytes, Encoding encoding,
                const std::vector<Encoding>& priority, std::wstring& text);
/// <summary>
/// 設定された文字コード名を内部値に変換する。
/// </summary>
/// <param name="name">INI に指定する文字コード名。</param>
/// <returns>
/// 対応する文字コード。不明な名前の場合は InvalidEncoding。
/// </returns>
Encoding ParseEncoding(const std::wstring& name);
/// <summary>
/// 自動判定の候補が競合したときに使う既定の優先順を設定する。
/// </summary>
/// <param name="priority">既定の優先順で置き換えるリスト。</param>
void DefaultEncodingPriority(std::vector<Encoding>& priority);

/// <summary>
/// Windows の絶対パスを返す。取得できない場合は空文字列を返す。
/// </summary>
/// <param name="path">絶対パスに変換する Windows パス。</param>
/// <returns>
/// Windows の絶対パス。入力が空か、変換できない場合は空文字列。
/// </returns>
std::wstring FullPath(const std::wstring& path);
/// <summary>
/// Susie から渡された ANSI パスを UTF-16 に変換する。
/// </summary>
/// <param name="path">NUL 終端の ANSI パス。</param>
/// <returns>
/// Windows の ANSI コードページで変換したパス。入力が NULL、空、または不正な場合は空文字列。
/// </returns>
std::wstring AnsiPath(LPCSTR path);
/// <summary>
/// 大文字・小文字を区別せず、Windows の順序比較で名前を照合する。
/// </summary>
/// <param name="a">比較する文字列。</param>
/// <param name="b">比較対象の文字列。</param>
/// <returns>
/// 大文字・小文字を無視して一致する場合は true。
/// </returns>
bool Equal(const std::wstring& a, const std::wstring& b);
/// <summary>
/// パスの最後の要素を、登録済みの文書拡張子と照合する。
/// </summary>
/// <param name="extensions">先頭のピリオドを含まない登録済み拡張子。</param>
/// <param name="path">照合するファイルのパス。</param>
/// <returns>
/// 最後のパス要素の拡張子が登録済みなら true。
/// </returns>
bool SupportsExtension(const std::vector<std::wstring>& extensions, const std::wstring& path);
/// <summary>
/// INI と設定画面で使う #RRGGBB を、上位から RGB の順に並ぶ整数に変換する。
/// </summary>
/// <param name="value">色の文字列。</param>
/// <param name="result">変換後の色の格納先。</param>
/// <returns>
/// 書式が正しければ true。
/// </returns>
bool ParseRgbColor(const std::wstring& value, DWORD& result);

/// <summary>
/// SPI の INI から、ファイル名指定のないセクションの値を取得する。
/// </summary>
/// <param name="text">INI の本文。</param>
/// <param name="plugin">Plugin セクションを読む場合は true。</param>
/// <param name="keys">取得するキーの一覧。</param>
/// <param name="values">キーごとの値の格納先。省略されたキーに対応する要素は保持する。</param>
/// <returns>
/// INI の構文が正しければ true。
/// </returns>
bool ReadSpiIniValues(const std::wstring& text, bool plugin, const std::vector<std::wstring>& keys,
                      std::vector<std::wstring>& values);

/// <summary>
/// SPI の INI の既定セクションで、指定したキーだけを差し替えるか追加する。
/// </summary>
/// <param name="text">編集する INI の本文。</param>
/// <param name="plugin">Plugin セクションを編集する場合は true。</param>
/// <param name="key">編集するキー。</param>
/// <param name="value">改行を含まない新しい値。</param>
/// <returns>
/// 変更を適用できた場合は true。
/// </returns>
bool UpdateSpiIniValue(std::wstring& text, bool plugin, const std::wstring& key, const std::wstring& value);

/// <summary>
/// SPI の INI を検証したときに検出できるエラー。
/// </summary>
enum class SpiIniErrorType {
    Syntax, PluginValue, DocumentValue, PageDimensions
};

/// <summary>
/// 設定画面がエラーを表示するための種別と、該当する行またはキー。
/// </summary>
struct SpiIniError {
    SpiIniErrorType type;
    size_t line;
    std::wstring key;
};

/// <summary>
/// SPI の INI の構文、プラグイン設定、既定の文書設定を保存前に検証する。
/// </summary>
/// <param name="text">保存予定の INI の本文。</param>
/// <param name="extensions">有効な拡張子一覧の格納先。</param>
/// <param name="error">検証に失敗した場合のエラー種別と位置の格納先。</param>
/// <param name="documentSettings">必要に応じて、検証済みの共通文書設定を受け取る。</param>
/// <returns>
/// 設定が有効であれば true。
/// </returns>
bool ValidateSpiIni(const std::wstring& text, std::vector<std::wstring>& extensions,
                    SpiIniError& error, Settings* documentSettings = NULL);

/// <summary>
/// SPI の Plugin セクションから拡張子一覧を取得する。
/// </summary>
/// <param name="spiIniPath">SPI と同名の INI ファイルのパス。</param>
/// <param name="extensions">拡張子一覧の格納先。Extensions キーがない場合は既存の値を保持する。</param>
/// <returns>
/// 成功時は Success、INI を読めない場合や値が不正な場合は対応するエラー。
/// </returns>
Result ReadRegisteredExtensions(const std::wstring& spiIniPath, std::vector<std::wstring>& extensions);
/// <summary>
/// 文書に適用する設定を読み込んで検証する。
/// </summary>
/// <param name="spiIniPath">SPI と同名の INI ファイルのパス。</param>
/// <param name="documentPath">開く文書のパス。</param>
/// <param name="settings">検証が完了した設定の格納先。失敗時は既存の値を保持する。</param>
/// <returns>
/// 成功時は Success、INI を読めない場合や設定が不正な場合は対応するエラー。
/// </returns>
/// <remarks>
/// ファイル別、フォルダー、SPI の順に、キーごとに最初に見つかった値を採用する。
/// </remarks>
Result ReadDocumentSettings(const std::wstring& spiIniPath, const std::wstring& documentPath, Settings& settings);

/// <summary>
/// 文書のページ境界を計算する。
/// </summary>
/// <param name="document">設定と本文を持つ文書。成功時にフォントとページ境界を更新する。</param>
/// <returns>
/// 成功時は Success、組版に失敗した場合は対応するエラー。
/// </returns>
/// <remarks>
/// プレーンテキストの段落または Markdown の表示ブロックを順に組版し、末尾に文書の終端を追加する。
/// </remarks>
Result Paginate(Document& document);
/// <summary>
/// 生成する BMP 1枚に必要なバイト数を返す。
/// </summary>
/// <param name="settings">ページの幅と高さを含む設定。</param>
/// <returns>
/// ヘッダーと行末のパディングを含む BMP のバイト数。
/// </returns>
DWORD BitmapSize(const Settings& settings);
/// <summary>
/// 0 始まりのページ番号を指定し、呼び出し側のバッファに BMP を書き込む。
/// </summary>
/// <param name="document">改ページ済みの文書。</param>
/// <param name="page">0 始まりのページ番号。</param>
/// <param name="output">BitmapSize が返すサイズ以上の書き込み可能なバッファ。</param>
/// <returns>
/// 成功時は Success、バッファが NULL、ページ番号が範囲外、または描画に失敗した場合は対応するエラー。
/// </returns>
Result RenderPage(const Document& document, size_t page, BYTE* output);

}
