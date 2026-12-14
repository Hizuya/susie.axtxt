#include "../src/common.h"
#include <cstdio>
#include <cstring>
#include <exception>
#include <stdexcept>

namespace {

using namespace axtxt;

/// <summary>
/// 検証の失敗をテスト実行側に伝え、残りのテストは続行できるようにする。
/// </summary>
/// <param name="condition">検証する条件。</param>
/// <param name="message">条件を満たさない場合に報告するメッセージ。</param>
/// <remarks>
/// 条件が偽の場合は std::runtime_error を送出する。
/// </remarks>
void Check(bool condition, const char* message)
{
    if (!condition) throw std::runtime_error(message);
}

/// <summary>
/// 文字列リテラル末尾の C の終端文字だけを除き、途中にあるゼロバイトは保持する。
/// </summary>
/// <param name="value">末尾に終端の NUL を含むバイト列。</param>
/// <returns>
/// 末尾の NUL だけを除いたバイト列。
/// </returns>
template <size_t N>
std::vector<char> Bytes(const char (&value)[N])
{
    return std::vector<char>(value, value + N - 1);
}

/// <summary>
/// コンソールのコードページに依存せず、変換後の UTF-16 の内容を比較する。
/// </summary>
/// <param name="bytes">末尾に終端の NUL を含む変換元のバイト列。</param>
/// <param name="encoding">変換に使用する文字コード。</param>
/// <param name="expected">期待する UTF-16 文字列。</param>
template <size_t N>
void ExpectText(const char (&bytes)[N], Encoding encoding, const wchar_t* expected)
{
    std::vector<Encoding> order;
    DefaultEncodingPriority(order);
    std::wstring text;
    Check(DecodeText(Bytes(bytes), encoding, order, text), "decoding rejected valid text");
    Check(text == expected, "decoded text did not match");
}

/// <summary>
/// 独立した作業フォルダーを管理し、テストが作成したファイルだけを削除する。
/// </summary>
class TestDirectory {
public:
    /// <summary>
    /// 複数のテストプロセスが衝突しないよう、システムが生成した一意の名前を使う。
    /// </summary>
    TestDirectory()
    {
        wchar_t temp[MAX_PATH];
        wchar_t unique[MAX_PATH];
        const DWORD length = GetTempPathW(_countof(temp), temp);
        Check(length && length < _countof(temp), "cannot locate the temporary directory");
        Check(GetTempFileNameW(temp, L"axt", 0, unique) != 0, "cannot reserve a test directory name");
        const BOOL removed = DeleteFileW(unique);
        Check(removed && CreateDirectoryW(unique, NULL), "cannot create the test directory");
        path_ = unique;
    }

    /// <summary>
    /// テストの検証が例外を投げた場合も、テスト用ファイルを片付ける。
    /// </summary>
    ~TestDirectory()
    {
        for (size_t i = 0; i < files_.size(); ++i) DeleteFileW(files_[i].c_str());
        RemoveDirectoryW(path_.c_str());
    }

    /// <summary>
    /// 対応するファイルが存在しなくても、絶対パスを返す。
    /// </summary>
    /// <param name="name">テスト用フォルダーからの相対ファイル名。</param>
    /// <returns>
    /// テスト用ファイルの絶対パス。
    /// </returns>
    std::wstring Path(const wchar_t* name) const { return path_ + L"\\" + name; }

    /// <summary>
    /// 必要に応じて UTF-8 の BOM を含め、テスト用 INI を指定どおりのバイト列で書き込む。
    /// </summary>
    /// <param name="name">テスト用フォルダーからの相対ファイル名。</param>
    /// <param name="text">書き込む NUL 終端のバイト列。BOM が必要な場合は先頭に含める。</param>
    void Write(const wchar_t* name, const char* text)
    {
        const std::wstring path = Path(name);
        files_.push_back(path);
        FILE* file = NULL;
        if (_wfopen_s(&file, path.c_str(), L"wb") != 0 || !file)
            throw std::runtime_error("cannot create a test INI");
        const size_t length = strlen(text);
        const size_t written = fwrite(text, 1, length, file);
        const int closed = fclose(file);
        Check(written == length && closed == 0, "cannot write a test INI");
    }

private:
    /// <summary>
    /// 一時ディレクトリの所有権が重複するコピーや代入を防ぐ。
    /// </summary>
    TestDirectory(const TestDirectory&) = delete;
    TestDirectory& operator=(const TestDirectory&) = delete;
    std::wstring path_;
    std::vector<std::wstring> files_;
};

/// <summary>
/// INI 読み込み時の BOM の扱いと、不正な入力を拒否することを確認する。
/// </summary>
void TestUtf8()
{
    std::wstring text;
    Check(DecodeUtf8(Bytes("\xef\xbb\xbf\xe6\x97\xa5"), text) && text == L"\x65e5", "UTF-8 BOM");
    Check(!DecodeUtf8(Bytes("\xc0\xaf"), text), "accepted overlong UTF-8");
    Check(!DecodeUtf8(Bytes("a\0b"), text), "accepted a NUL inside INI text");
    Check(!DecodeUtf8(Bytes("\xff\xfe" "A\0"), text), "accepted UTF-16 as a UTF-8 INI");
}

/// <summary>
/// Unicode の明示指定・自動判定と、改行の正規化を確認する。
/// </summary>
void TestUnicodeBody()
{
    ExpectText("A\r\nB\rC\n", Auto, L"A\nB\nC\n");
    ExpectText("\xff\xfe" "A\0" "\x0d\0" "B\0", Auto, L"A\nB");
    ExpectText("\xfe\xff" "\0A\0\x0d\0B", Auto, L"A\nB");
    ExpectText("A\0B\0" "\x0a\0", Auto, L"AB\n");
    ExpectText("\0A\0B\0\x0a", Auto, L"AB\n");
    ExpectText("Hi \xf0\x9f\x98\x80", Utf8, L"Hi \xd83d\xde00");

    std::vector<Encoding> order;
    DefaultEncodingPriority(order);
    std::wstring text;
    Check(!DecodeText(Bytes("\xff\xfe\0\xd8"), Auto, order, text), "accepted an unpaired UTF-16 surrogate");
    Check(!DecodeText(Bytes("\0\0\xfe\xff" "\0\0\0A"), Auto, order, text), "accepted unsupported UTF-32");
    Check(!DecodeText(Bytes("\xef\xbb\xbf" "A"), Cp932, order, text), "ignored a contradictory BOM");
}

/// <summary>
/// 2種類のカナシフトを含め、日本語エンコーディングの既知のバイト列を検証する。
/// </summary>
void TestJapaneseBody()
{
    const wchar_t* japan = L"\x65e5\x672c";
    ExpectText("\x93\xfa\x96\x7b", Cp932, japan);
    ExpectText("\xc6\xfc\xcb\xdc", EucJp, japan);
    ExpectText("\xc6\xfc\x8f\xb0\xa1\x8f\xa2\xaf\x8e\xa6", EucJp, L"\x65e5\x4e02\x02d8\xff66");
    std::vector<Encoding> order;
    DefaultEncodingPriority(order);
    std::wstring text;
    Check(!DecodeText(Bytes("\x8f\xb0"), EucJp, order, text), "accepted an incomplete EUC-JP supplementary character");
    ExpectText("\x1b$BF|K\\\x1b(B", Auto, japan);
    ExpectText("\x1b$BF|K\\\x1b(I" "6E" "\x1b(B", Auto, L"\x65e5\x672c\xff76\xff85");
    ExpectText("\x1b$BF|K\\\x0e" "6E" "\x0f\x1b(B", Auto, L"\x65e5\x672c\xff76\xff85");
}

/// <summary>
/// 評価が同じ候補を優先順で選びつつ、BOM が優先されることを確認する。
/// </summary>
void TestEncodingPriority()
{
    const std::vector<char> bytes = Bytes("\xe0\xa1");
    std::vector<Encoding> order;
    DefaultEncodingPriority(order);
    std::wstring cp932, euc, actual;
    Check(DecodeText(bytes, Cp932, order, cp932), "invalid CP932 fixture");
    Check(DecodeText(bytes, EucJp, order, euc) && cp932 != euc, "fixture is not ambiguous");
    Check(DecodeText(bytes, Auto, order, actual) && actual == cp932, "default priority");
    order.insert(order.begin(), EucJp);
    Check(DecodeText(bytes, Auto, order, actual) && actual == euc, "overridden priority");
    Check(DecodeText(Bytes("\xef\xbb\xbf" "A"), Auto, order, actual) && actual == L"A", "priority ignored BOM");

    TestDirectory files;
    files.Write(L"sample.ini", "[Document]\nEncoding=Shift_JIS\nEncodingPriority=EUC-JP,shift_jis\n");
    Settings settings;
    Check(ReadDocumentSettings(files.Path(L"sample.ini"), files.Path(L"sample.txt"), settings) == Success,
          "could not read Shift_JIS in both encoding settings");
    Check(settings.encoding == Cp932, "Shift_JIS did not resolve to CP932");
    Check(settings.priority.size() >= 2 && settings.priority[0] == EucJp && settings.priority[1] == Cp932,
          "shift_jis did not resolve to CP932 in the requested priority order");
}

/// <summary>
/// INI が CP 付きと数字だけの両方の表記を受け付け、対応する文字コードに解決することを確認する。
/// </summary>
void TestCodePageNames()
{
    /// <summary>
    /// 入力するコードページ番号と、解決される内部の文字エンコーディング。
    /// </summary>
    struct CodePageCase { const char* number; Encoding expected; };
    const CodePageCase cases[] = {
        { "65001", Utf8 }, { "1200", Utf16Le }, { "1201", Utf16Be }, { "932", Cp932 },
        { "20932", EucJp }, { "51932", Cp51932 }, { "50220", Iso2022Jp },
        { "50221", Iso2022JpKana }, { "50222", Iso2022JpShiftKana }
    };
    TestDirectory files;
    for (size_t i = 0; i < _countof(cases); ++i) {
        const std::string number(cases[i].number);
        Settings settings;
        const std::string withPrefix = "[Document]\nEncoding=cP" + number + "\nEncodingPriority=" + number + "\n";
        files.Write(L"sample.ini", withPrefix.c_str());
        Check(ReadDocumentSettings(files.Path(L"sample.ini"), files.Path(L"sample.txt"), settings) == Success &&
              settings.encoding == cases[i].expected && settings.priority.front() == cases[i].expected,
              "prefixed Encoding or numeric EncodingPriority did not resolve");
        const std::string numeric = "[Document]\nEncoding=" + number + "\nEncodingPriority=CP" + number + "\n";
        files.Write(L"sample.ini", numeric.c_str());
        Check(ReadDocumentSettings(files.Path(L"sample.ini"), files.Path(L"sample.txt"), settings) == Success &&
              settings.encoding == cases[i].expected && settings.priority.front() == cases[i].expected,
              "numeric Encoding or prefixed EncodingPriority did not resolve");
    }

    ExpectText("\xa1\xc1", EucJp, L"\x301c");
    ExpectText("\xa1\xc1\x8e\xa6", Cp51932, L"\xff5e\xff66");
    const std::vector<char> japanese = Bytes("\xc6\xfc\xcb\xdc\xa1\xc1");
    Settings settings;
    std::wstring text;
    Check(DecodeText(japanese, Auto, settings.priority, text) && text == L"\x65e5\x672c\x301c",
          "CP51932 changed the default automatic detection");
    files.Write(L"sample.ini", "[Document]\nEncodingPriority=51932\n");
    Check(ReadDocumentSettings(files.Path(L"sample.ini"), files.Path(L"sample.txt"), settings) == Success &&
          DecodeText(japanese, Auto, settings.priority, text) && text == L"\x65e5\x672c\xff5e",
          "CP51932 was not considered in the configured priority");
    Check(!DecodeText(Bytes("\x8f\xb0\xa1"), Cp51932, settings.priority, text), "CP51932 accepted a JIS X 0212 sequence");
    Check(!DecodeText(Bytes("\xfe\xfe"), Cp51932, settings.priority, text), "CP51932 accepted an unmapped sequence");
}

/// <summary>
/// 書庫や本文を開かずに、拡張子登録の動作を確認する。
/// </summary>
void TestExtensionRegistration()
{
    TestDirectory files;
    files.Write(L"sample.ini", "[Plugin]\nExtensions=txt,.LOG,*.data,log\n[Document]\nExtensions=zip\n");
    std::vector<std::wstring> extensions;
    Check(ReadRegisteredExtensions(files.Path(L"sample.ini"), extensions) == Success && extensions.size() == 3,
          "extension normalization or deduplication");
    Check(SupportsExtension(extensions, L"C:\\a.b\\report.LOG"), "case-insensitive extension");
    Check(!SupportsExtension(extensions, L"C:\\a.txt\\report"), "matched a directory extension");
    Check(!SupportsExtension(extensions, L"report.zip"), "document settings registered an extension");
}

/// <summary>
/// キー単位の優先順位、ワイルドカードの照合、SPI 専用の設定を確認する。
/// </summary>
void TestLayeredSettings()
{
    TestDirectory files;
    const std::wstring spi = files.Path(L"preview.ini");
    const std::wstring path = files.Path(L"Chapter1.txt");
    files.Write(L"preview.ini", "[Plugin]\nFileIniExtension=.one\nFolderIniExtension=.all\n"
        "[Document]\nFontSize=20\nFontWeight=400\nHeight=560\nEncoding=CP932\n"
        "[Document:*.txt]\nWidth=640\nFontWeight=500\n"
        "[Document:Chapter1.txt]\nMarginTop=30\n");
    files.Write(L".all", "\xef\xbb\xbf[Plugin]\nFileIniExtension=.wrong\n"
        "[Document]\nFontWeight=600\nMarginTop=25\n"
        "[Document:chapter*.txt]\nFontSize=25\nFontSize=26\n"
        "[Document:chapter?.txt]\nFontSize=27\n"
        "[Document:chapter1.txt]\nPageNumberPosition=BottomCenter\n");
    files.Write(L"Chapter1.txt.one", "[Document]\nEncoding=Auto\nPageNumberFormat={page} / {pages}\n"
        "[Document:*.txt]\nFontWeight=900\n");
    Settings settings;
    Check(ReadDocumentSettings(spi, path, settings) == Success, "could not resolve the three INIs");
    Check(settings.encoding == Auto && settings.pageNumberFormat == L"{page} / {pages}", "file overrides");
    Check(settings.fontSize == 27 && settings.fontWeight == 600 && settings.top == 25, "folder overrides");
    Check(settings.width == 640 && settings.height == 560, "SPI defaults and wildcard section");
    Check(settings.pageNumberPosition == PageNumberPosition::BottomCenter, "page number positioning");
}

/// <summary>
/// 疑問符1つで Unicode の補助文字1つにも一致することを確認する。
/// </summary>
void TestWildcardCharacter()
{
    TestDirectory files;
    files.Write(L".axtxt", "[Document]\nFontSize=23\n[Document:report?.txt]\nFontSize=32\n");
    Settings settings;
    const std::wstring spi = files.Path(L"missing.ini");
    Check(ReadDocumentSettings(spi, files.Path(L"report\xd83d\xde00.txt"), settings) == Success &&
          settings.fontSize == 32, "a supplementary Unicode character should match one question mark");
    Check(ReadDocumentSettings(spi, files.Path(L"report12.txt"), settings) == Success &&
          settings.fontSize == 23, "question mark should not match two characters");
}

/// <summary>
/// 再読み込みが既定値から始まり、設定が不正なら直前の有効な設定が保たれることを確認する。
/// </summary>
void TestSettingsReload()
{
    TestDirectory files;
    const std::wstring spi = files.Path(L"preview.ini");
    const std::wstring document = files.Path(L"novel.txt");
    Settings settings;
    files.Write(L"preview.ini", "[Document]\nFontSize=40\nPageNumberFontSize=15\n");
    Check(ReadDocumentSettings(spi, document, settings) == Success && settings.fontSize == 40,
          "initial settings");
    files.Write(L"preview.ini", "[Document]\nFontWeight=700\n");
    Check(ReadDocumentSettings(spi, document, settings) == Success &&
          settings.fontSize == 24 && settings.pageNumberFontSize == 0 && settings.fontWeight == 700,
          "reload retained a removed setting");
    files.Write(L"preview.ini", "[Document]\nFontSize=12\nWidth=20\nMarginLeft=64\n");
    Check(ReadDocumentSettings(spi, document, settings) == InvalidData &&
          settings.fontSize == 24 && settings.fontWeight == 700,
          "invalid reload published a partial settings snapshot");
}

/// <summary>
/// フォームでの更新が、INI のコメントとパターン別の設定を保持することを確認する。
/// </summary>
void TestSpiIniEditing()
{
    std::wstring text = L"; コメント\r\n[Plugin]\r\nExtensions=txt\r\n[Document]\r\n"
        L"FontSize=20\r\n[DOCUMENT]\r\nfOnTsIzE  =  21  \r\n"
        L"[Document:*.txt]\r\nFontSize=45\r\n";
    Check(UpdateSpiIniValue(text, false, L"FontSize", L"24"), "could not edit existing field");
    Check(text == L"; コメント\r\n[Plugin]\r\nExtensions=txt\r\n[Document]\r\n"
        L"FontSize=20\r\n[DOCUMENT]\r\nfOnTsIzE  =  24  \r\n"
        L"[Document:*.txt]\r\nFontSize=45\r\n", "INI update modified other lines or spacing");
    Check(UpdateSpiIniValue(text, false, L"PageNumberPosition", L"BottomCenter"), "could not insert new field");
    Check(text.find(L"[DOCUMENT]\r\nPageNumberPosition=BottomCenter\r\n") != std::wstring::npos,
          "new field not inserted into the last matching section");

    const wchar_t* const fields[] = { L"FontSize", L"TextColor" };
    const std::vector<std::wstring> keys(fields, fields + _countof(fields));
    std::vector<std::wstring> values(2, L"default");
    Check(ReadSpiIniValues(text, false, keys, values) && values[0] == L"24" && values[1] == L"default",
          "editor did not resolve default-section values");

    Check(UpdateSpiIniValue(text, true, L"Extensions", L"txt,log"), "could not edit plugin field");
    std::vector<std::wstring> extensions;
    SpiIniError error = {};
    Settings preview;
    preview.fontSize = 18;
    Check(ValidateSpiIni(text, extensions, error, &preview) && extensions.size() == 2 && extensions[1] == L"log",
          "valid INI did not produce an updated extension list");
    Check(preview.fontSize == 24 && preview.pageNumberPosition == PageNumberPosition::BottomCenter,
          "preview did not receive the common document settings");
    Check(!ValidateSpiIni(text + L"[Document]\r\nWidth=1", extensions, error, &preview) &&
          error.type == SpiIniErrorType::PageDimensions && preview.width == Settings().width,
          "invalid page dimensions changed the preview settings");
    Check(!ValidateSpiIni(text + L"[Document]\r\nHeight=130", extensions, error) &&
          error.type == SpiIniErrorType::PageDimensions, "accepted a page too short for one body line");
    Check(!ValidateSpiIni(text + L"[Document]\r\nPageNumberMargin=2000", extensions, error) &&
          error.type == SpiIniErrorType::PageDimensions, "accepted a page number margin that displaced every body line");
    Check(!ValidateSpiIni(text + L"[Plugin]\r\nExtensions=", extensions, error) &&
          error.type == SpiIniErrorType::PluginValue && error.key == L"Extensions", "accepted invalid extension list");
    Check(!ValidateSpiIni(text + L"Unexpected text", extensions, error) &&
          error.type == SpiIniErrorType::Syntax && error.line > 1, "accepted a broken INI line");

    std::wstring newSection = L"; 既存コメント";
    Check(UpdateSpiIniValue(newSection, true, L"Extensions", L"txt") &&
          newSection == L"; 既存コメント\r\n\r\n[Plugin]\r\nExtensions=txt\r\n",
          "could not add a plugin section to an INI without final newline");
}

/// <summary>
/// インストール済みのフォントや配布 INI を変更せず、小さいページでテストする設定を作る。
/// </summary>
/// <param name="document">テスト用のフォントと小さいページ寸法を設定する文書。</param>
void SetTestPage(Document& document)
{
    document.settings.width = 201;
    document.settings.height = 128;
    document.settings.left = 8;
    document.settings.top = 8;
    document.settings.right = 8;
    document.settings.bottom = 8;
    document.settings.fontSize = 18;
    document.settings.lineSpacing = 6;
}

/// <summary>
/// ページ境界の順序、改ページの再実行、ページ番号欄の確保を確認する。
/// </summary>
void TestPagination()
{
    Document document;
    SetTestPage(document);
    for (int i = 0; i < 32; ++i) document.text.append(L"Short line\n");
    Check(Paginate(document) == Success && document.boundaries.size() > 2, "initial pagination");
    const size_t base = document.boundaries.size();
    Check(document.boundaries.front().paragraph == 0 && document.boundaries.front().line == 0,
          "the first page must start at the beginning");
    Check(document.boundaries.back().paragraph == document.text.size(), "the last boundary must mark EOF");
    for (size_t i = 1; i < document.boundaries.size(); ++i) {
        const Cursor& previous = document.boundaries[i - 1];
        const Cursor& current = document.boundaries[i];
        Check(previous.paragraph < current.paragraph ||
              (previous.paragraph == current.paragraph && previous.line < current.line),
              "page boundaries are not in strictly increasing order");
    }
    Check(Paginate(document) == Success && document.boundaries.size() == base, "repagination accumulated pages");
    document.settings.pageNumberPosition = PageNumberPosition::TopCenter;
    document.settings.pageNumberFontSize = 12;
    document.settings.pageNumberMargin = 48;
    Check(Paginate(document) == Success && document.boundaries.size() > base, "numbered pages did not reserve space");
    const size_t numbered = document.boundaries.size();
    document.settings.pageNumberMargin = 1000;
    Check(Paginate(document) == InvalidData && document.boundaries.size() == numbered,
          "invalid geometry discarded the previous page index");
}

/// <summary>
/// Markdown の入れ子、文字範囲、文字参照と、ブロック内の改ページを確認する。
/// </summary>
void TestMarkdown()
{
    Document document;
    SetTestPage(document);
    document.text = L"# **\x592a*\x5b57*** &amp; &#x1F4D6;\n\n"
                    L"> quote\n\n"
                    L"7. first\n"
                    L"   - nested\n"
                    L"8. next\n\n"
                    L"~~~text\nalpha **literal**\n\nomega\n~~~\n\n"
                    L"---\n\n"
                    L"<em>raw</em> ![alt](image.png) [label][ref]\n\n[ref]: https://example.com\n";
    Check(ParseMarkdown(document) == Success && document.markdown, "parse Markdown document");
    std::vector<MarkdownBlock> blocks;
    for (size_t i = 0; i < document.markdownBlocks.size(); ++i) {
        const MarkdownBlock& block = document.markdownBlocks[i];
        if (block.type != MarkdownBlockType::Blank) blocks.push_back(block);
    }
    Check(blocks.size() == 8, "unexpected Markdown block count");
    Check(document.markdownBlocks[1].type == MarkdownBlockType::Blank &&
          document.markdownBlocks[1].blankLines == 1, "heading blank line was not preserved");
    const MarkdownBlock& heading = blocks[0];
    Check(heading.type == MarkdownBlockType::Heading && heading.heading == 1 &&
          heading.text == L"\x592a\x5b57 & \xd83d\xdcd6",
          "heading text or entities");
    Check(heading.spans.size() == 2 && heading.spans[0].style == MarkdownBold &&
          heading.spans[1].style == (MarkdownBold | MarkdownItalic) &&
          heading.spans[1].range.startPosition == 1 && heading.spans[1].range.length == 1,
          "nested Markdown styles or UTF-16 range");
    Check(blocks[1].quoteDepth == 1 && blocks[1].text == L"quote", "quote block");
    Check(blocks[2].marker == L"7." && blocks[3].listDepth == 2 && blocks[3].marker == L"\x2022" &&
          blocks[4].marker == L"8.", "nested and ordered list markers");
    Check(blocks[5].type == MarkdownBlockType::Code && blocks[5].text == L"alpha **literal**\n\nomega" &&
          blocks[5].spans.empty(), "fenced code lost literal text or blank line");
    Check(blocks[6].type == MarkdownBlockType::Rule &&
          blocks[7].text == L"<em>raw</em> alt label" && blocks[7].spans.size() == 1 &&
          blocks[7].spans[0].style == MarkdownLink, "rule, raw HTML, image alternative or link");
    Check(Paginate(document) == Success && document.boundaries.size() > 2, "Markdown pagination");

    document.text = L"~~~\n";
    for (unsigned i = 0; i < 24; ++i) document.text.append(L"Line of code\n");
    document.text.append(L"~~~\n");
    Check(ParseMarkdown(document) == Success && Paginate(document) == Success &&
          document.boundaries.size() > 2 && document.boundaries[1].paragraph == 0 &&
          document.boundaries[1].line > 0 && document.boundaries.back().paragraph == 1,
          "long Markdown block did not split at a display line");
    const size_t pageCount = document.boundaries.size() - 1;
    std::vector<BYTE> bitmap(BitmapSize(document.settings));
    for (size_t i = 0; i < pageCount; ++i)
        Check(RenderPage(document, i, bitmap.data()) == Success, "render a Markdown continuation");

    document.text.clear();
    Check(ParseMarkdown(document) == Success && document.markdownBlocks.empty() &&
          Paginate(document) == Success && document.boundaries.size() == 2 &&
          RenderPage(document, 0, bitmap.data()) == Success, "empty Markdown page");
}


/// <summary>
/// GitHub 形式の書式を解析し、長い表の行と脚注を改ページして描画する。
/// </summary>
void TestGitHubMarkdown()
{
    Document document;
    SetTestPage(document);
    document.text = L"~~**old**~~ www.example.com mail@example.com [^later][^first][^later]\n\n"
                    L"- [ ] open\n"
                    L"- [X] done\n\n"
                    L"7. [x] ordered\n"
                    L"8. ordinary\n\n"
                    L"| Name | Center | Right |\n"
                    L"| :--- | :---: | ---: |\n"
                    L"| `cell` | ";
    for (unsigned i = 0; i < 40; ++i) document.text += L"word ";
    document.text += L"| ~~end~~ |\n\n"
                     L"> [!WARNING]\n"
                     L"> **Look**\n\n"
                     L"Body.\n\n"
                     L"[^first]: Second note.\n"
                     L"[^later]: First note.";
    for (unsigned i = 0; i < 64; ++i) document.text += L" note words";

    Check(ParseMarkdown(document) == Success, "parse GitHub Markdown");
    std::vector<const MarkdownBlock*> blocks;
    for (size_t i = 0; i < document.markdownBlocks.size(); ++i) {
        const MarkdownBlock& block = document.markdownBlocks[i];
        if (block.type != MarkdownBlockType::Blank) blocks.push_back(&block);
    }
    Check(blocks.size() == 13, "unexpected GitHub Markdown block count");

    const MarkdownBlock& inlineText = *blocks[0];
    Check(inlineText.text == L"old www.example.com mail@example.com \u00b9\u00b2\u00b9" &&
          inlineText.spans.size() == 3 &&
          inlineText.spans[0].style == (MarkdownBold | MarkdownStrikethrough) &&
          inlineText.spans[1].style == MarkdownLink && inlineText.spans[2].style == MarkdownLink,
          "strikethrough, autolinks or numbered footnote references");
    Check(blocks[1]->marker.empty() && blocks[1]->task == MarkdownTask::Unchecked && blocks[1]->text == L"open" &&
          blocks[2]->marker.empty() && blocks[2]->task == MarkdownTask::Checked && blocks[2]->text == L"done" &&
          blocks[3]->marker == L"7." && blocks[3]->task == MarkdownTask::Checked &&
          blocks[4]->marker == L"8." && blocks[4]->task == MarkdownTask::None,
          "unchecked, checked and ordered task lists");

    const MarkdownBlock& header = *blocks[5];
    const MarkdownBlock& row = *blocks[6];
    Check(header.type == MarkdownBlockType::TableRow && header.tableHeader && header.cells.size() == 3 &&
          header.cells[2].text == L"Right" && row.type == MarkdownBlockType::TableRow && !row.tableHeader &&
          row.cells.size() == 3, "table header and body");
    Check(row.cells[0].text == L"cell" && row.cells[0].alignment == DWRITE_TEXT_ALIGNMENT_LEADING &&
          row.cells[0].spans.size() == 1 && row.cells[0].spans[0].style == MarkdownMonospace &&
          row.cells[1].alignment == DWRITE_TEXT_ALIGNMENT_CENTER &&
          row.cells[2].alignment == DWRITE_TEXT_ALIGNMENT_TRAILING &&
          row.cells[2].spans.size() == 1 && row.cells[2].spans[0].style == MarkdownStrikethrough,
          "cell alignment and inline formatting");
    Check(blocks[7]->text == L"Warning" && blocks[7]->admonitions.size() == 1 && blocks[7]->admonitions[0].depth == 1 &&
          blocks[8]->text == L"Look" && blocks[8]->admonitions.size() == 1 &&
          blocks[8]->admonitions[0].id == blocks[7]->admonitions[0].id &&
          blocks[9]->text == L"Body." && blocks[9]->admonitions.empty(),
          "admonition title, body and end");
    Check(blocks[10]->type == MarkdownBlockType::Heading && blocks[11]->marker == L"1." &&
          blocks[11]->text.compare(0, 11, L"First note.") == 0 &&
          blocks[12]->marker == L"2." && blocks[12]->text == L"Second note.",
          "footnote definitions in first-reference order");

    Check(Paginate(document) == Success, "paginate GitHub Markdown");
    const size_t rowIndex = &row - document.markdownBlocks.data();
    const size_t noteIndex = blocks[11] - document.markdownBlocks.data();
    bool splitRow = false, splitNote = false;
    std::vector<BYTE> bitmap(BitmapSize(document.settings));
    for (size_t i = 0; i + 1 < document.boundaries.size(); ++i) {
        const Cursor& page = document.boundaries[i];
        splitRow = splitRow || (page.paragraph == rowIndex && page.line > 0);
        splitNote = splitNote || (page.paragraph == noteIndex && page.line > 0);
        Check(RenderPage(document, i, bitmap.data()) == Success, "render GitHub Markdown page");
    }
    Check(splitRow && splitNote, "long table row and footnote must continue on the next page");
}

/// <summary>
/// 画像を目視せず、BMP ヘッダー、4バイト境界への行の埋め合わせ、出力範囲を検証する。
/// </summary>
void TestBitmap()
{
    Document document;
    SetTestPage(document);
    Check(Paginate(document) == Success && document.boundaries.size() == 2, "empty document page count");
    std::vector<BYTE> bitmap(BitmapSize(document.settings), 0xff);
    Check(RenderPage(document, 1, &bitmap[0]) == InvalidData, "accepted an out-of-range page");
    Check(RenderPage(document, 0, NULL) == InvalidData, "accepted a null bitmap buffer");
    Check(RenderPage(document, 0, &bitmap[0]) == Success, "rendering an empty page failed");

    BITMAPFILEHEADER file;
    BITMAPINFOHEADER info;
    memcpy(&file, &bitmap[0], sizeof(file));
    memcpy(&info, &bitmap[sizeof(file)], sizeof(info));
    const DWORD stride = 604;
    Check(file.bfType == 0x4d42 && file.bfSize == bitmap.size() &&
          file.bfOffBits == sizeof(file) + sizeof(info), "wrong BMP file header");
    Check(info.biWidth == 201 && info.biHeight == 128 && info.biBitCount == 24 &&
          info.biSizeImage == stride * 128, "wrong BMP image header");
    for (DWORD y = 0; y < 128; ++y) {
        const size_t row = file.bfOffBits + y * stride;
        Check(bitmap[row] == 255 && bitmap[row + stride - 1] == 0, "background or padding mismatch");
    }
}

}

/// <summary>
/// すべてのテストを実行し、失敗があれば nmake や CI に失敗を返す。
/// </summary>
/// <returns>
/// すべて成功した場合は 0、失敗があれば 1。
/// </returns>
int main()
{
    /// <summary>
    /// 実行する単体テストと、結果に表示する名前。
    /// </summary>
    struct Test { const char* name; void (*run)(); };
    const Test tests[] = {
        { "UTF-8 INI decoding", TestUtf8 },
        { "Unicode body and newlines", TestUnicodeBody },
        { "Japanese body encodings", TestJapaneseBody },
        { "Encoding priority", TestEncodingPriority },
        { "Code page names", TestCodePageNames },
        { "Extension registration", TestExtensionRegistration },
        { "Layered INI settings", TestLayeredSettings },
        { "Wildcard character matching", TestWildcardCharacter },
        { "Settings reload", TestSettingsReload },
        { "SPI INI editing", TestSpiIniEditing },
        { "Pagination and number layout", TestPagination },
        { "Markdown parsing, pagination and output", TestMarkdown },
        { "GitHub Markdown parsing, pagination and output", TestGitHubMarkdown },
        { "BMP headers and bounds", TestBitmap }
    };
    int failures = 0;
    for (size_t i = 0; i < _countof(tests); ++i) {
        try {
            tests[i].run();
            printf("PASS %s\n", tests[i].name);
        } catch (const std::exception& error) {
            fprintf(stderr, "FAIL %s: %s\n", tests[i].name, error.what());
            ++failures;
        }
    }
    return failures ? 1 : 0;
}
