#include "layout.h"
#include <d2d1.h>
#include <dwrite_2.h>
#include <wrl/client.h>
#include <wrl/implements.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <utility>

namespace axtxt {
namespace {

using Microsoft::WRL::ComPtr;

/// <summary>
/// 全角の縦線を省略したルビで、親文字の開始位置を判定するための文字種。
/// </summary>
enum class RubyScript { Other, Han, Hiragana, Katakana, Latin, Greek, Cyrillic };

/// <summary>
/// UTF-16 の次のコードポイントを読み、サロゲートペアをまとめて進める。
/// </summary>
/// <param name="text">読み取る文字列。</param>
/// <param name="offset">読み取り位置。読み取ったコード単位数だけ進める。</param>
/// <returns>
/// 次のコードポイント。
/// </returns>
UINT32 NextCodePoint(const std::wstring& text, size_t& offset)
{
    const UINT32 lead = text[offset++];
    if (lead >= 0xd800 && lead <= 0xdbff && offset < text.size()) {
        const UINT32 trail = text[offset];
        if (trail >= 0xdc00 && trail <= 0xdfff) {
            ++offset;
            return 0x10000u + ((lead - 0xd800u) << 10) + (trail - 0xdc00u);
        }
    }
    return lead;
}

/// <summary>
/// ルビ記法で親文字の範囲を判定するために、文字種を分類する。
/// </summary>
/// <param name="cp">判定するコードポイント。</param>
/// <param name="previous">長音符や結合文字の判定に使う直前の文字種。</param>
/// <returns>
/// 親文字の判定に使う文字種。
/// </returns>
RubyScript RubyCharacter(UINT32 cp, RubyScript previous)
{
    if (cp == L'ー' || cp == 0xff70)
        return previous == RubyScript::Hiragana || previous == RubyScript::Katakana ? previous : RubyScript::Other;
    if (cp == 0x3099 || cp == 0x309a || cp == 0xff9e || cp == 0xff9f ||
        (cp >= 0xfe00 && cp <= 0xfe0f) || (cp >= 0xe0100 && cp <= 0xe01ef))
        return previous;
    if (cp == L'仝' || cp == L'々' || cp == L'〆' || cp == L'〇' || cp == L'ヶ' ||
        (cp >= 0x3400 && cp <= 0x4dbf) || (cp >= 0x4e00 && cp <= 0x9fff) ||
        (cp >= 0xf900 && cp <= 0xfaff) || (cp >= 0x20000 && cp <= 0x2ebef) ||
        (cp >= 0x2ebf0 && cp <= 0x2ee5f) || (cp >= 0x2f800 && cp <= 0x2fa1f) ||
        (cp >= 0x30000 && cp <= 0x323af))
        return RubyScript::Han;
    if ((cp >= 0x3041 && cp <= 0x3096) || (cp >= 0x309d && cp <= 0x309f))
        return RubyScript::Hiragana;
    if ((cp >= 0x30a1 && cp <= 0x30fa) || (cp >= 0x30fd && cp <= 0x30ff) ||
        (cp >= 0x31f0 && cp <= 0x31ff) || (cp >= 0xff66 && cp <= 0xff9d))
        return RubyScript::Katakana;
    if ((cp >= L'A' && cp <= L'Z') || (cp >= L'a' && cp <= L'z') ||
        (cp >= 0xff21 && cp <= 0xff3a) || (cp >= 0xff41 && cp <= 0xff5a))
        return RubyScript::Latin;
    if ((cp >= 0xc0 && cp <= 0x024f) || (cp >= 0x0370 && cp <= 0x052f) ||
        (cp >= 0x1e00 && cp <= 0x1fff)) {
        const wchar_t character = static_cast<wchar_t>(cp);
        WORD type = 0;
        if (GetStringTypeW(CT_CTYPE1, &character, 1, &type) && (type & C1_ALPHA)) {
            if ((cp >= 0x0370 && cp <= 0x03ff) || cp >= 0x1f00) return RubyScript::Greek;
            if (cp >= 0x0400 && cp <= 0x052f) return RubyScript::Cyrillic;
            return RubyScript::Latin;
        }
    }
    return RubyScript::Other;
}

/// <summary>
/// 元の本文を保持したまま、ルビ記法を取り除いた表示用本文と親文字の範囲を作る。
/// </summary>
/// <param name="document">プレーンテキストとルビ設定を持つ文書。解析結果も同じ文書に格納する。</param>
void PrepareRubyText(Document& document)
{
    document.rubyText.clear();
    document.ruby.clear();
    if (document.markdown || !document.settings.aozoraRuby) return;

    // 青空文庫の外字注記のうち、ルビ記号そのものを表す3種類を先に識別する。
    struct Literal { const wchar_t* notation; size_t length; wchar_t value; };
    const Literal literals[] = {
        { L"※［＃始め二重山括弧、1-1-52］", _countof(L"※［＃始め二重山括弧、1-1-52］") - 1, L'《' },
        { L"※［＃終わり二重山括弧、1-1-53］", _countof(L"※［＃終わり二重山括弧、1-1-53］") - 1, L'》' },
        { L"※［＃縦線、1-1-35］", _countof(L"※［＃縦線、1-1-35］") - 1, L'｜' }
    };
    std::wstring source;
    std::vector<bool> literal;
    source.reserve(document.text.size());
    literal.reserve(document.text.size());
    for (size_t offset = 0; offset < document.text.size();) {
        wchar_t ch = document.text[offset++];
        bool escaped = false;
        if (ch == L'※') {
            for (const Literal& entry : literals) {
                if (document.text.compare(offset - 1, entry.length, entry.notation) != 0) continue;
                offset += entry.length - 1;
                ch = entry.value;
                escaped = true;
                break;
            }
        }
        source.push_back(ch);
        literal.push_back(escaped);
    }

    const size_t none = std::wstring::npos;
    size_t written = 0, marker = none, runStart = 0;
    RubyScript script = RubyScript::Other;
    for (size_t offset = 0; offset < source.size();) {
        const wchar_t ch = source[offset];
        if (ch == L'\n' || ch == L'\r' || ch == L'\u2028' || ch == L'\u2029') {
            marker = none;
        } else if (!literal[offset] && ch == L'｜') {
            marker = offset;
        } else if (!literal[offset] && ch == L'《') {
            size_t close = offset + 1;
            while (close < source.size()) {
                const wchar_t next = source[close];
                if (next == L'\n' || next == L'\r' || next == L'\u2028' || next == L'\u2029' ||
                    (!literal[close] && (next == L'《' || next == L'》' || next == L'｜'))) break;
                ++close;
            }
            const size_t begin = marker != none ? marker + 1 : (script == RubyScript::Other ? offset : runStart);
            if (begin < offset && close > offset + 1 && close < source.size() && source[close] == L'》' &&
                source.find_first_not_of(L" \t\u3000", offset + 1) < close &&
                source.find_first_not_of(L" \t\u3000", begin) < offset) {
                const size_t prefix = marker != none ? marker : begin;
                document.rubyText.append(source, written, prefix - written);
                RubySpan span = { static_cast<UINT32>(document.rubyText.size()), static_cast<UINT32>(offset - begin),
                    source.substr(offset + 1, close - offset - 1) };
                document.rubyText.append(source, begin, offset - begin);
                document.ruby.push_back(std::move(span));
                written = close + 1;
                offset = written;
                marker = none;
                script = RubyScript::Other;
                continue;
            }
            marker = none;
            script = RubyScript::Other;
            // 壊れた候補は原文に残し、次の記号や改行から解析を再開する。
            offset = close;
            continue;
        }
        const size_t start = offset;
        const RubyScript current = RubyCharacter(NextCodePoint(source, offset), script);
        if (current != script) runStart = start;
        script = current;
    }
    document.rubyText.append(source, written, std::wstring::npos);
}

/// <summary>
/// プレーンテキストの組版に渡す本文を選ぶ。
/// </summary>
/// <param name="document">原文とルビ解析後の本文を持つ文書。</param>
/// <returns>
/// ルビが有効なら解析後の本文、無効なら原文。
/// </returns>
const std::wstring& PlainText(const Document& document)
{
    return document.settings.aozoraRuby ? document.rubyText : document.text;
}

/// <summary>
/// 解決済みのハンドルが通常のファイルを指すことを確かめる。
/// </summary>
/// <param name="file">読み取り専用で開いたハンドル。</param>
/// <returns>デバイス、ボリューム、ディレクトリ、代替データストリームを除く通常のファイルなら true。</returns>
bool IsImageFile(HANDLE file)
{
    FILE_STANDARD_INFO info = {};
    if (GetFileType(file) != FILE_TYPE_DISK ||
        !GetFileInformationByHandleEx(file, FileStandardInfo, &info, sizeof(info)) || info.Directory)
        return false;

    const DWORD modes[] = { VOLUME_NAME_DOS, VOLUME_NAME_GUID };
    for (size_t i = 0; i < _countof(modes); ++i) {
        const DWORD length = GetFinalPathNameByHandleW(file, NULL, 0, modes[i]);
        if (!length) continue;
        std::wstring path(length, L'\0');
        const DWORD copied = GetFinalPathNameByHandleW(file, &path[0], length, modes[i]);
        if (!copied || copied >= length) continue;
        path.resize(copied);
        size_t root = std::wstring::npos;
        if (path.compare(0, 8, L"\\\\?\\UNC\\") == 0) {
            const size_t server = path.find(L'\\', 8);
            if (server != std::wstring::npos) root = path.find(L'\\', server + 1);
        } else if (path.compare(0, 11, L"\\\\?\\Volume{") == 0) {
            root = path.find(L'\\', 11);
        } else if (path.size() > 6 && path.compare(0, 4, L"\\\\?\\") == 0 && path[5] == L':' && path[6] == L'\\') {
            root = 6;
        }
        if (root != std::wstring::npos && root + 1 < path.size() && path.back() != L'\\' &&
            path.find(L':', root + 1) == std::wstring::npos) return true;
    }
    return false;
}

/// <summary>
/// カラーテーブルを持たない 24 ビット BMP の、先頭ピクセルまでのオフセット。
/// </summary>
const DWORD kPixelOffset = sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER);

/// <summary>
/// 左右の余白を除いた描画幅を返す。
/// </summary>
/// <param name="s">ページ幅と左右の余白を含む設定。</param>
/// <returns>
/// 本文に使える幅。単位はピクセル。
/// </returns>
UINT32 ContentWidth(const Settings& s) { return s.width - s.left - s.right; }
/// <summary>
/// ヘッダー・フッターの領域を確保する前の描画可能な高さを返す。
/// </summary>
/// <param name="s">ページの高さと上下の余白を含む設定。</param>
/// <returns>
/// ページ番号欄を差し引く前の描画可能な高さ。単位はピクセル。
/// </returns>
UINT32 ContentHeight(const Settings& s) { return s.height - s.top - s.bottom; }
/// <summary>
/// 24 ビット BMP の各行のサイズを4バイト境界に切り上げる。
/// </summary>
/// <param name="s">ページ幅を含む設定。</param>
/// <returns>
/// 行末のパディングを含む 1 行のバイト数。
/// </returns>
DWORD BitmapStride(const Settings& s) { return (s.width * 3 + 3) & ~3; }

/// <summary>
/// 現在の設定で RGB サブピクセル描画を使うか判定する。
/// </summary>
/// <param name="settings">ClearType の強度と描画モードを含む設定。</param>
/// <returns>
/// RGB サブピクセル描画を使う場合は true。
/// </returns>
bool UsesClearType(const Settings& settings)
{
    return settings.clearTypeLevel > 0.0f && settings.renderingMode != DWRITE_RENDERING_MODE_ALIASED;
}

/// <summary>
/// 最初に見つかったフォントを選ぶ。候補がなければ Windows の UI フォントを使う。
/// </summary>
/// <param name="collection">検索する DirectWrite のフォントコレクション。</param>
/// <param name="candidates">優先順に並んだフォントファミリー名。</param>
/// <param name="selected">選択したフォントファミリー名の格納先。</param>
/// <param name="index">コレクション内のファミリーのインデックスの格納先。</param>
/// <returns>
/// 成功時は S_OK、フォントの取得に失敗した場合は対応する HRESULT。
/// </returns>
/// <remarks>
/// 候補も Windows のメッセージ用フォントも見つからない場合は、コレクションの先頭を使う。
/// </remarks>
HRESULT FindFamily(IDWriteFontCollection* collection, const std::vector<std::wstring>& candidates,
                   std::wstring& selected, UINT32& index)
{
    BOOL found;
    for (size_t i = 0; i < candidates.size(); ++i) {
        const HRESULT status = collection->FindFamilyName(candidates[i].c_str(), &index, &found);
        if (FAILED(status)) return status;
        if (found) {
            selected = candidates[i];
            return S_OK;
        }
    }
    NONCLIENTMETRICSW metrics = {};
    metrics.cbSize = sizeof(metrics);
    if (SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, metrics.cbSize, &metrics, 0)) {
        const HRESULT status = collection->FindFamilyName(metrics.lfMessageFont.lfFaceName, &index, &found);
        if (FAILED(status)) return status;
        if (found) {
            selected = metrics.lfMessageFont.lfFaceName;
            return S_OK;
        }
    }

    // 最小構成の Windows にも、少なくとも1つのフォントファミリーがある。
    ComPtr<IDWriteFontFamily> family;
    ComPtr<IDWriteLocalizedStrings> names;
    UINT32 length = 0;
    index = 0;
    HRESULT status = collection->GetFontFamily(index, family.GetAddressOf());
    if (SUCCEEDED(status)) status = family->GetFamilyNames(names.GetAddressOf());
    if (SUCCEEDED(status)) status = names->GetStringLength(0, &length);
    if (FAILED(status)) return status;
    selected.resize(length + 1);
    status = names->GetString(0, &selected[0], length + 1);
    selected.resize(length);
    return status;
}

/// <summary>
/// ベースラインの位置と行全体の高さをピクセル単位で保持する。
/// </summary>
struct LineMetrics {
    float height, baseline;
};

/// <summary>
/// アセント・ディセント・行送りの余分な高さを、デザイン単位からピクセルに換算する。
/// </summary>
/// <param name="metrics">フォントのデザイン単位での寸法。</param>
/// <param name="size">ピクセル単位のフォントサイズ。</param>
/// <returns>
/// ピクセル単位の行の高さとベースラインの位置。
/// </returns>
LineMetrics MeasureFontLine(const DWRITE_FONT_METRICS& metrics, float size)
{
    const float scale = size / metrics.designUnitsPerEm;
    const float ascent = metrics.ascent * scale;
    const float descent = metrics.descent * scale;
    const float leading = (std::max)(0.0f, metrics.lineGap * scale);
    LineMetrics line = { std::ceil(ascent + descent + leading), ascent + leading / 2 };
    return line;
}

/// <summary>
/// ページ番号のサイズが Auto なら本文と同じサイズを返す。
/// </summary>
/// <param name="settings">ページ番号用と本文用のフォントサイズを含む設定。</param>
/// <returns>
/// 実際に使うページ番号のフォントサイズ。単位はピクセル。
/// </returns>
int PageNumberSize(const Settings& settings)
{
    return settings.pageNumberFontSize ? settings.pageNumberFontSize : settings.fontSize;
}

/// <summary>
/// 本文の上に領域を確保する配置かどうかを調べる。
/// </summary>
/// <param name="position">ページ番号の配置。</param>
/// <returns>
/// 上段の左、中央、右のいずれかなら true。
/// </returns>
bool IsTop(PageNumberPosition position)
{
    return position == PageNumberPosition::TopLeft || position == PageNumberPosition::TopCenter ||
           position == PageNumberPosition::TopRight;
}

/// <summary>
/// 設定された水平方向の位置を DirectWrite の揃え方に変換する。
/// </summary>
/// <param name="position">ページ番号の配置。</param>
/// <returns>
/// 対応する DirectWrite の水平方向の揃え方。
/// </returns>
DWRITE_TEXT_ALIGNMENT NumberAlignment(PageNumberPosition position)
{
    switch (position) {
    case PageNumberPosition::TopCenter:
    case PageNumberPosition::BottomCenter:
        return DWRITE_TEXT_ALIGNMENT_CENTER;
    case PageNumberPosition::TopRight:
    case PageNumberPosition::BottomRight:
        return DWRITE_TEXT_ALIGNMENT_TRAILING;
    default:
        return DWRITE_TEXT_ALIGNMENT_LEADING;
    }
}

/// <summary>
/// 大文字・小文字を区別せず、指定の2種類のプレースホルダーを展開する。
/// </summary>
/// <param name="format">ページ番号の書式。</param>
/// <param name="page">1 始まりのページ番号。</param>
/// <param name="pages">総ページ数。</param>
/// <returns>
/// {page} と {pages} を展開したラベル。
/// </returns>
std::wstring FormatPageNumber(const std::wstring& format, size_t page, size_t pages)
{
    const std::wstring current = std::to_wstring(page);
    const std::wstring total = std::to_wstring(pages);
    std::wstring label;
    label.reserve(format.size());
    for (size_t offset = 0; offset < format.size();) {
        const size_t remaining = format.size() - offset;
        const wchar_t* token = format.c_str() + offset;
        if (remaining >= 6 && CompareStringOrdinal(token, 6, L"{page}", 6, TRUE) == CSTR_EQUAL) {
            label.append(current);
            offset += 6;
        } else if (remaining >= 7 && CompareStringOrdinal(token, 7, L"{pages}", 7, TRUE) == CSTR_EQUAL) {
            label.append(total);
            offset += 7;
        } else {
            label.push_back(format[offset++]);
        }
    }
    return label;
}

/// <summary>
/// DirectWrite で画像やルビ、縦中横の場所を確保する。実際の描画は本文のクリップ内で行う。
/// </summary>
class InlineSlot : public Microsoft::WRL::RuntimeClass<
    Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>, IDWriteInlineObject> {
public:
    InlineSlot(float width, float height, float baseline, BOOL supportsSideways, DWRITE_BREAK_CONDITION breaks)
        : metrics_(DWRITE_INLINE_OBJECT_METRICS{ width, height, baseline, supportsSideways }), breaks_(breaks) {}

    IFACEMETHODIMP Draw(void*, IDWriteTextRenderer*, FLOAT, FLOAT, BOOL, BOOL, IUnknown*) { return S_OK; }
    IFACEMETHODIMP GetMetrics(DWRITE_INLINE_OBJECT_METRICS* result)
    {
        *result = metrics_;
        return S_OK;
    }
    IFACEMETHODIMP GetOverhangMetrics(DWRITE_OVERHANG_METRICS* result)
    {
        const DWRITE_OVERHANG_METRICS empty = {};
        *result = empty;
        return S_OK;
    }
    IFACEMETHODIMP GetBreakConditions(DWRITE_BREAK_CONDITION* before, DWRITE_BREAK_CONDITION* after)
    {
        *before = *after = breaks_;
        return S_OK;
    }
private:
    DWRITE_INLINE_OBJECT_METRICS metrics_;
    DWRITE_BREAK_CONDITION breaks_;
};

/// <summary>
/// インライン画像の配置に必要な寸法と、画像を置く表示行。
/// </summary>
struct MarkdownImageLayout {
    const MarkdownBitmap* bitmap;
    UINT32 position, line;
    float width, height, baseline;
};

/// <summary>
/// Markdown の文字列または表のセルの組版結果。
/// </summary>
struct MarkdownTextLayout {
    ComPtr<IDWriteTextLayout> text;
    std::vector<DWRITE_TEXT_RANGE> inlineCode;
    std::vector<MarkdownImageLayout> images;
    std::vector<float> lineTops;
    UINT32 lineCount = 0;
    float lineHeight = 0.0f, baseline = 0.0f, inlinePaddingY = 0.0f;

    /// <summary>組版全体の左上を基準にした表示行の上端。</summary>
    /// <param name="line">表示行の番号。行数を指定すると末尾の座標。</param>
    float LineTop(UINT32 line) const { return lineTops.empty() ? line * lineHeight : lineTops[line]; }
};

/// <summary>
/// Markdown ブロックの組版結果と、改ページ・描画で共有する寸法。
/// </summary>
struct MarkdownLayout : MarkdownTextLayout {
    ComPtr<IDWriteTextLayout> marker;
    std::vector<MarkdownTextLayout> cells;
    float textIndent = 0.0f, markerIndent = 0.0f, quoteStep = 0.0f;
    float taskOffset = 0.0f, taskSize = 0.0f;
    float paddingX = 0.0f, paddingY = 0.0f, headingRuleSpace = 0.0f, cellWidth = 0.0f;

    /// <summary>
    /// ページに置く表示行と背景の余白、末尾の見出し罫線に必要な高さを返す。
    /// </summary>
    /// <param name="first">ページに入る最初の表示行。</param>
    /// <param name="last">ページに入る範囲の直後の表示行。</param>
    /// <returns>
    /// ページに占める高さ。単位はピクセル。
    /// </returns>
    float Height(UINT32 first, UINT32 last) const
    {
        return LineTop(last) - LineTop(first) + 2.0f * paddingY +
               (last == lineCount ? headingRuleSpace : 0.0f);
    }
};

/// <summary>
/// 縦中横にする数字の位置、半角数字2桁の横組み、文字枠内に置くための寸法を保持する。
/// </summary>
struct TateChuYokoPlacement {
    ComPtr<IDWriteTextLayout> digits;
    UINT32 position, line;
    float scaleX, x, y;
};

/// <summary>
/// 親文字または読みに使う DirectWrite の一行組版と、送り量・文字枠の位置を保持する。
/// </summary>
struct RubyRun {
    ComPtr<IDWriteTextLayout> layout;
    float advance, frameTop, size;
    std::vector<TateChuYokoPlacement> tateChuYoko;
};

/// <summary>
/// 段落内の親文字とルビの組、改ページと描画に使う表示行番号と送り量を保持する。
/// </summary>
struct RubyPlacement {
    UINT32 position, line;
    float advance;
    RubyRun base, reading;
};

/// <summary>
/// プレーンテキストの段落を組版した結果と、別に描画するルビ付きの組や縦中横を保持する。
/// </summary>
struct PlainParagraph {
    ComPtr<IDWriteTextLayout> text;
    std::vector<RubyPlacement> ruby;
    std::vector<TateChuYokoPlacement> tateChuYoko;
    UINT32 lineCount;
};

/// <summary>
/// 文字を上から下に、列を右から左に送る縦書きの方向を設定する。
/// </summary>
/// <param name="format">方向を設定する DirectWrite の書式。</param>
/// <returns>
/// DirectWrite の処理結果。
/// </returns>
HRESULT SetVerticalDirection(IDWriteTextFormat* format)
{
    HRESULT status = format->SetReadingDirection(DWRITE_READING_DIRECTION_TOP_TO_BOTTOM);
    if (SUCCEEDED(status)) status = format->SetFlowDirection(DWRITE_FLOW_DIRECTION_RIGHT_TO_LEFT);
    return status;
}

/// <summary>
/// 1文書の改ページや描画に使う DirectWrite オブジェクトと寸法情報を保持する。
/// </summary>
class TextLayout {
public:
    /// <summary>
    /// 文書に使うフォントを選び、現在の設定でページに収まる行数を計算する。
    /// </summary>
    /// <param name="document">フォントやページ寸法の設定、Markdown のリストの深さを持つ文書。</param>
    /// <param name="selected">使用する確定済みのファミリー名。空なら設定の候補から選ぶ。</param>
    /// <param name="resolved">実際に選択したファミリー名の格納先。不要な場合は NULL。</param>
    /// <returns>
    /// 成功時は S_OK、本文が1行も収まらない場合は E_INVALIDARG、その他の失敗時は対応する HRESULT。
    /// </returns>
    /// <remarks>
    /// 本文の書式を作成し、改ページ前にフォントの寸法からページ番号欄を確保する。
    /// </remarks>
    HRESULT Initialize(const Document& document, const std::wstring& selected, std::wstring* resolved);
    /// <summary>
    /// 折り返し前後の文脈を保ったまま、段落を1つ組版する。
    /// </summary>
    /// <param name="document">段落を含む文書と解析済みのルビ情報。</param>
    /// <param name="start">段落の開始位置。単位は UTF-16 コード単位。</param>
    /// <param name="length">段落の長さ。単位は UTF-16 コード単位。</param>
    /// <param name="layout">段落の組版結果の格納先。</param>
    /// <returns>
    /// DirectWrite の組版結果を表す HRESULT。
    /// </returns>
    /// <remarks>
    /// 組版には DirectWrite のシステムフォールバックを使用する。
    /// </remarks>
    HRESULT Paragraph(const Document& document, UINT32 start, UINT32 length, PlainParagraph& layout) const;
    /// <summary>
    /// 要求されたページの番号ラベルを1行分作る。
    /// </summary>
    /// <param name="document">ページ番号の設定とページ境界を持つ文書。</param>
    /// <param name="index">0 始まりのページ番号。</param>
    /// <param name="layout">ラベルの組版結果の格納先。</param>
    /// <returns>
    /// 成功時と番号を表示しない場合は S_OK、組版に失敗した場合は対応する HRESULT。
    /// </returns>
    /// <remarks>
    /// 番号を表示しない場合は layout を更新しない。番号の書式展開と組版は描画時に行う。
    /// </remarks>
    HRESULT PageNumber(const Document& document, size_t index, ComPtr<IDWriteTextLayout>& layout) const;
    /// <summary>
    /// 出力先の描画面にアンチエイリアスの設定を適用する。
    /// </summary>
    /// <param name="settings">アンチエイリアスやコントラストなどの描画設定。</param>
    /// <param name="target">描画設定を適用する Direct2D の描画先。</param>
    /// <returns>
    /// 描画パラメーターの作成結果を表す HRESULT。
    /// </returns>
    HRESULT ApplyTextRendering(const Settings& settings, ID2D1RenderTarget* target) const;
    /// <summary>
    /// 現在のページに収まる本文の行数を返す。
    /// </summary>
    /// <returns>
    /// 1 ページに収まる本文の行数。
    /// </returns>
    UINT32 RowsPerPage() const { return rowsPerPage_; }
    /// <summary>
    /// 隣り合う本文のベースライン間の距離を返す。
    /// </summary>
    /// <returns>
    /// ベースライン間の距離。単位はピクセル。
    /// </returns>
    float Pitch() const { return pitch_; }
    /// <summary>
    /// 本文の描画を始める Y 座標を返す。
    /// </summary>
    /// <returns>
    /// ページ上端からの本文開始位置。単位はピクセル。
    /// </returns>
    float BodyTop() const { return bodyTop_; }
    /// <summary>
    /// ページ番号欄を除いた本文領域の高さを返す。
    /// </summary>
    float BodyHeight() const { return bodyHeight_; }
    /// <summary>
    /// 本文が縦書きかを返す。
    /// </summary>
    bool Vertical() const { return vertical_; }
    /// <summary>
    /// ページ先頭の行または列で、本文の外側に確保するルビ領域を返す。
    /// </summary>
    float RubyCross() const { return rubyCross_; }
    /// <summary>
    /// 横書きで、表示行の上端から親文字の文字枠上端までの位置を返す。
    /// </summary>
    float BodyFrameTop() const { return bodyFrameTop_; }
    /// <summary>
    /// 本文の行送り方向で、ルビ領域とページに収まる行・列が占める範囲を返す。
    /// </summary>
    float PlainCross() const { return rubyCross_ + bodyLineHeight_ + (rowsPerPage_ - 1) * pitch_; }
    /// <summary>
    /// Markdown ブロックを組版し、行高とインデントを取得する。
    /// </summary>
    /// <param name="block">表示する Markdown ブロック。</param>
    /// <param name="settings">書式の基準になる文書設定。</param>
    /// <param name="out">組版と改ページに使う寸法の格納先。</param>
    /// <param name="linkBrush">描画時のリンク色。改ページ時は NULL。</param>
    /// <returns>
    /// 成功時は S_OK、組版に失敗した場合は対応する HRESULT。
    /// </returns>
    HRESULT Markdown(const MarkdownBlock& block, const Settings& settings, MarkdownLayout& out,
                     ID2D1Brush* linkBrush = NULL) const;
    /// <summary>
    /// ページ番号欄の Y 座標を返す。
    /// </summary>
    /// <returns>
    /// ページ上端からのページ番号欄の位置。単位はピクセル。
    /// </returns>
    float NumberTop() const { return numberTop_; }
    /// <summary>
    /// ページ番号欄の高さを返す。
    /// </summary>
    /// <returns>
    /// ページ番号欄の高さ。単位はピクセル。番号を表示しない場合はゼロ。
    /// </returns>
    float NumberHeight() const { return numberLine_.height; }
private:
    /// <summary>
    /// 折り返しに使う行または列の長さを返す。
    /// </summary>
    float InlineLimit() const { return vertical_ ? bodyHeight_ : width_; }
    HRESULT CreatePlainLayout(const wchar_t* text, UINT32 length, float width, float height,
                              IDWriteTextLayout** layout) const;
    HRESULT SetPlainSlot(IDWriteTextLayout* layout, DWRITE_TEXT_RANGE range, float advance, float cross) const;
    HRESULT LayoutTateChuYoko(IDWriteTextLayout* layout, const wchar_t* text,
                             std::vector<TateChuYokoPlacement>& placements) const;
    HRESULT PlainLine(const wchar_t* text, UINT32 length, float size, bool reading, RubyRun& out) const;
    HRESULT DistributeRuby(const std::wstring& reading, RubyPlacement& out) const;
    HRESULT FormatMarkdownText(const MarkdownBlock& block, const MarkdownText& content, const Settings& settings,
                               float width, MarkdownTextLayout& out, ID2D1Brush* linkBrush) const;

    ComPtr<IDWriteFactory2> factory_;
    ComPtr<IDWriteTextFormat> format_, tateChuYokoFormat_;
    ComPtr<IDWriteTypography> verticalTypography_;
    float width_, pitch_, bodyTop_, bodyHeight_, bodyLineHeight_, numberTop_, listStep_, listMarkerWidth_;
    float quoteStep_;
    LineMetrics numberLine_, bodyLine_;
    DWRITE_FONT_METRICS fontMetrics_;
    float rubyCross_, rubySize_, emTop_, bodyFrameTop_;
    bool vertical_;
    UINT32 rowsPerPage_;
};

HRESULT TextLayout::Initialize(const Document& document, const std::wstring& selected,
                               std::wstring* resolved)
{
    const Settings& settings = document.settings;
    HRESULT status = DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory2),
                         reinterpret_cast<IUnknown**>(factory_.GetAddressOf()));
    if (FAILED(status)) return status;
    ComPtr<IDWriteFontCollection> collection;
    status = factory_->GetSystemFontCollection(collection.GetAddressOf());
    if (FAILED(status)) return status;

    UINT32 index;
    std::wstring name = selected;
    if (name.empty()) {
        status = FindFamily(collection.Get(), settings.fonts, name, index);
    } else {
        BOOL found;
        status = collection->FindFamilyName(name.c_str(), &index, &found);
        if (SUCCEEDED(status) && !found) status = E_FAIL;
    }
    if (FAILED(status)) return status;

    ComPtr<IDWriteFontFamily> family;
    ComPtr<IDWriteFont> font;
    const DWRITE_FONT_WEIGHT weight = static_cast<DWRITE_FONT_WEIGHT>(settings.fontWeight);
    status = collection->GetFontFamily(index, family.GetAddressOf());
    if (SUCCEEDED(status)) status = family->GetFirstMatchingFont(weight,
        DWRITE_FONT_STRETCH_NORMAL, DWRITE_FONT_STYLE_NORMAL, font.GetAddressOf());
    if (FAILED(status)) return status;

    DWRITE_FONT_METRICS metrics;
    font->GetMetrics(&metrics);
    if (!metrics.designUnitsPerEm || !(metrics.ascent + metrics.descent)) return E_FAIL;
    fontMetrics_ = metrics;
    vertical_ = !document.markdown && settings.vertical;
    rubySize_ = settings.fontSize * (settings.rubySizePercent / 100.0f);
    rubyCross_ = document.ruby.empty() || document.markdown ? 0.0f : MeasureFontLine(metrics, rubySize_).height;
    const float fontSize = static_cast<float>(settings.fontSize);
    LineMetrics body = MeasureFontLine(metrics, fontSize);
    emTop_ = static_cast<float>(metrics.ascent) / (metrics.ascent + metrics.descent);
    if (rubyCross_ > 0 && !vertical_) {
        // 和文グリフの縦原点から、横書きのベースラインに対する文字枠上端を求める。
        ComPtr<IDWriteFontFace> face;
        const UINT32 reference = L'田';
        UINT16 glyph = 0;
        DWRITE_GLYPH_METRICS glyphMetrics = {};
        if (SUCCEEDED(font->CreateFontFace(face.GetAddressOf())) &&
            SUCCEEDED(face->GetGlyphIndices(&reference, 1, &glyph)) && glyph &&
            SUCCEEDED(face->GetDesignGlyphMetrics(&glyph, 1, &glyphMetrics))) {
            emTop_ = static_cast<float>(glyphMetrics.verticalOriginY) / metrics.designUnitsPerEm;
        }
    }
    bodyFrameTop_ = (std::max)(0.0f, body.baseline - emTop_ * fontSize);
    if (vertical_) body.baseline = fontSize / 2;
    bodyLine_ = body;
    const PageNumberPosition position = settings.pageNumberPosition;
    // 番号を上に配置する場合は本文の開始位置も下げ、下に配置する場合は本文領域の高さだけを減らす。
    float reserved = 0.0f;
    bodyTop_ = static_cast<float>(settings.top);
    numberTop_ = 0.0f;
    numberLine_ = LineMetrics();
    if (position != PageNumberPosition::None) {
        numberLine_ = MeasureFontLine(metrics, static_cast<float>(PageNumberSize(settings)));
        reserved = numberLine_.height + static_cast<float>(settings.pageNumberMargin);
        if (IsTop(position)) {
            numberTop_ = bodyTop_;
            bodyTop_ += reserved;
        } else {
            numberTop_ = static_cast<float>(settings.height - settings.bottom) - numberLine_.height;
        }
    }
    bodyHeight_ = static_cast<float>(ContentHeight(settings)) - reserved;
    bodyLineHeight_ = body.height;
    pitch_ = body.height + (std::max)(rubyCross_, static_cast<float>(settings.lineSpacing));
    width_ = static_cast<float>(ContentWidth(settings));
    const float size = fontSize;
    const unsigned listDepth = document.markdownListDepth;
    const unsigned quoteDepth = document.markdownQuoteDepth;
    listMarkerWidth_ = (std::min)(size * 1.4f, width_ / 4.0f);
    // 引用の縦線を固定し、引用とリストが重なっても本文幅を少なくとも半分残す。
    const float quoteBudget = width_ * (listDepth ? 0.25f : 0.5f);
    quoteStep_ = quoteDepth ? (std::min)(size * 0.65f, quoteBudget / quoteDepth) : 0.0f;
    const float listBudget = width_ / 2.0f - listMarkerWidth_ - quoteStep_ * quoteDepth;
    listStep_ = listDepth ? (std::min)(size * 1.75f, (std::max)(0.0f, listBudget) / listDepth) : 0.0f;
    const float cross = vertical_ ? width_ : bodyHeight_;
    if (body.height <= 0 || bodyHeight_ <= 0 || body.height + rubyCross_ > cross) return E_INVALIDARG;
    // 最初の行の上、または右端の列の右にもルビが入る領域を確保する。
    rowsPerPage_ = 1 + static_cast<UINT32>((cross - body.height - rubyCross_) / pitch_);

    status = factory_->CreateTextFormat(name.c_str(), collection.Get(), weight,
        DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, static_cast<float>(settings.fontSize),
        L"ja-jp", format_.GetAddressOf());
    if (SUCCEEDED(status) && vertical_) status = SetVerticalDirection(format_.Get());
    if (SUCCEEDED(status)) status = format_->SetWordWrapping(!document.markdown && settings.characterWrap
        ? DWRITE_WORD_WRAPPING_CHARACTER : DWRITE_WORD_WRAPPING_EMERGENCY_BREAK);
    if (SUCCEEDED(status)) status = format_->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM,
                                                             pitch_, body.baseline);
    if (SUCCEEDED(status) && vertical_) {
        // DirectWrite は vkna だけを指定すると既定の vpal の位置補正を使わないため、両方を明示する。
        const DWRITE_FONT_FEATURE features[] = {
            { static_cast<DWRITE_FONT_FEATURE_TAG>(DWRITE_MAKE_OPENTYPE_TAG('v', 'p', 'a', 'l')),
                settings.disableVpal ? 0u : 1u },
            { static_cast<DWRITE_FONT_FEATURE_TAG>(DWRITE_MAKE_OPENTYPE_TAG('v', 'k', 'n', 'a')),
                settings.disableVkna ? 0u : 1u }
        };
        status = factory_->CreateTypography(verticalTypography_.GetAddressOf());
        if (SUCCEEDED(status)) status = verticalTypography_->AddFontFeature(features[0]);
        if (SUCCEEDED(status)) status = verticalTypography_->AddFontFeature(features[1]);
    }
    if (SUCCEEDED(status) && vertical_ && settings.tateChuYoko) {
        status = factory_->CreateTextFormat(name.c_str(), collection.Get(), weight, DWRITE_FONT_STYLE_NORMAL,
            DWRITE_FONT_STRETCH_NORMAL, fontSize, L"ja-jp", tateChuYokoFormat_.GetAddressOf());
        if (SUCCEEDED(status)) status = tateChuYokoFormat_->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    }
    if (FAILED(status)) return status;

    if (resolved) *resolved = name;
    return S_OK;
}

/// <summary>
/// 縦中横の対象となる半角数字かを判定する。
/// </summary>
/// <param name="ch">対象の文字。</param>
/// <returns>
/// ASCII の 0～9 の場合は true。
/// </returns>
bool IsAsciiDigit(wchar_t ch)
{
    return ch >= L'0' && ch <= L'9';
}

/// <summary>
/// 数字列の一部とみなす、半角または全角の数字かを判定する。
/// </summary>
/// <param name="ch">対象の文字。</param>
/// <returns>
/// 半角または全角の 0～9 の場合は true。
/// </returns>
bool IsNumberDigit(wchar_t ch)
{
    return IsAsciiDigit(ch) || (ch >= L'０' && ch <= L'９');
}

/// <summary>
/// 隣接する文字が2桁を数値や識別子の一部にするかを判定する。
/// </summary>
/// <param name="ch">2桁に隣接する文字。</param>
/// <param name="next">対象の2桁から見てさらに外側の文字。</param>
/// <returns>
/// 2桁を独立した数字として扱わない場合は true。
/// </returns>
bool JoinsDigitPair(wchar_t ch, wchar_t next)
{
    const RubyScript script = RubyCharacter(ch, RubyScript::Other);
    return IsNumberDigit(ch) || script == RubyScript::Latin || script == RubyScript::Greek ||
           script == RubyScript::Cyrillic || ch == L'_' || ch == L'＿' ||
           ((ch == L'.' || ch == L',' || ch == L'．' || ch == L'，') && IsNumberDigit(next));
}

/// <summary>
/// 本文全体で前後関係を確認し、指定範囲内の独立した半角数字2桁を組版先の位置に対応付ける。
/// </summary>
/// <param name="source">ルビ記法を除いた表示用本文、またはルビ無効時の原文。</param>
/// <param name="begin">抽出対象範囲の開始位置。</param>
/// <param name="end">抽出対象範囲の直後の位置。</param>
/// <param name="position">抽出対象範囲が組版先に始まる位置。</param>
/// <param name="out">見つかった位置を末尾に追加する格納先。</param>
void FindTateChuYoko(const std::wstring& source, UINT32 begin, UINT32 end, UINT32 position,
                    std::vector<TateChuYokoPlacement>& out)
{
    for (UINT32 start = begin; start + 1 < end; ++start) {
        if (!IsAsciiDigit(source[start]) || !IsAsciiDigit(source[start + 1])) continue;
        const UINT32 next = start + 2;
        const wchar_t before = start ? source[start - 1] : 0;
        const wchar_t beforeNext = start > 1 ? source[start - 2] : 0;
        const wchar_t after = next < source.size() ? source[next] : 0;
        const wchar_t afterNext = next + 1 < source.size() ? source[next + 1] : 0;
        // 小数点の直後は、整数部を省略した小数でも縦中横にしない。
        if (before == L'.' || before == L'．' ||
            JoinsDigitPair(before, beforeNext) || JoinsDigitPair(after, afterNext)) continue;

        TateChuYokoPlacement placement = {};
        placement.position = position + start - begin;
        out.push_back(std::move(placement));
        ++start;
    }
}

/// <summary>
/// プレーンテキスト内の指定範囲を一つのインラインオブジェクトに置き換える。
/// </summary>
/// <param name="layout">本文の組版。</param>
/// <param name="range">一まとまりとして扱う UTF-16 の範囲。</param>
/// <param name="advance">行・列方向に確保する送り量。</param>
/// <param name="cross">送り方向と直交する枠の寸法。</param>
/// <returns>
/// DirectWrite の処理結果。
/// </returns>
HRESULT TextLayout::SetPlainSlot(IDWriteTextLayout* layout, DWRITE_TEXT_RANGE range, float advance, float cross) const
{
    const float width = vertical_ ? cross : advance;
    const float height = vertical_ ? advance : cross;
    auto slot = Microsoft::WRL::Make<InlineSlot>(width, height, bodyLine_.baseline,
        TRUE, DWRITE_BREAK_CONDITION_NEUTRAL);
    return slot ? layout->SetInlineObject(slot.Get(), range) : E_OUTOFMEMORY;
}

/// <summary>
/// 抽出済みの2桁を横組みにして、本文中に一文字分の分割されない枠を確保する。
/// </summary>
/// <param name="layout">縦書き本文またはルビの親文字の組版。</param>
/// <param name="text">layout に渡した UTF-16 の文字列。</param>
/// <param name="placements">対象位置を持つ縦中横の一覧。組版と寸法も同じ一覧に格納する。</param>
/// <returns>
/// DirectWrite の処理結果。
/// </returns>
HRESULT TextLayout::LayoutTateChuYoko(IDWriteTextLayout* layout, const wchar_t* text,
                                     std::vector<TateChuYokoPlacement>& placements) const
{
    const float em = tateChuYokoFormat_->GetFontSize();
    for (TateChuYokoPlacement& placement : placements) {
        HRESULT status = factory_->CreateTextLayout(text + placement.position, 2, tateChuYokoFormat_.Get(),
            em, em, placement.digits.GetAddressOf());
        DWRITE_OVERHANG_METRICS ink = {};
        if (SUCCEEDED(status)) status = placement.digits->GetOverhangMetrics(&ink);
        if (FAILED(status)) return status;

        // 文字の送り幅ではなく、字形の見える範囲を枠の中央に置く。
        const float inkWidth = em + ink.left + ink.right;
        placement.scaleX = inkWidth > em ? em / inkWidth : 1.0f;
        placement.x = -em / 2 - (em + ink.right - ink.left) * placement.scaleX / 2;
        placement.y = (ink.top - ink.bottom) / 2;

        const DWRITE_TEXT_RANGE range = { placement.position, 2 };
        // 半角数字の向きにより DirectWrite は幅を送りに使うため、両軸を一文字分にそろえる。
        status = SetPlainSlot(layout, range, em, em);
        if (FAILED(status)) return status;
    }
    return S_OK;
}

/// <summary>
/// 段落内の位置順に並んだルビまたは縦中横に、折り返し後の行・列番号を設定する。
/// </summary>
/// <param name="lines">DirectWrite が返した空でない行・列の寸法一覧。</param>
/// <param name="placements">段落内の位置で整列された対象の一覧。</param>
template <class Placement>
void SetPlainLineNumbers(const std::vector<DWRITE_LINE_METRICS>& lines, std::vector<Placement>& placements)
{
    UINT32 line = 0, end = lines[0].length;
    for (Placement& placement : placements) {
        while (placement.position >= end && line + 1 < lines.size()) end += lines[++line].length;
        placement.line = line;
    }
}

/// <summary>
/// 本文やルビを組版し、縦書きの場合はフォント機能を適用してから寸法を計測できるようにする。
/// </summary>
/// <param name="text">組版対象の文字列。</param>
/// <param name="length">文字列の長さ。単位は UTF-16 コード単位。</param>
/// <param name="width">組版の幅。</param>
/// <param name="height">組版の高さ。</param>
/// <param name="layout">組版結果の格納先。</param>
/// <returns>
/// DirectWrite の処理結果。
/// </returns>
HRESULT TextLayout::CreatePlainLayout(const wchar_t* text, UINT32 length, float width, float height,
                                     IDWriteTextLayout** layout) const
{
    HRESULT status = factory_->CreateTextLayout(text, length, format_.Get(), width, height, layout);
    if (SUCCEEDED(status) && verticalTypography_ && length) {
        const DWRITE_TEXT_RANGE range = { 0, length };
        status = (*layout)->SetTypography(verticalTypography_.Get(), range);
    }
    return status;
}

/// <summary>
/// 親文字または読みを折り返さずに組版して、行内の送り量を測る。
/// </summary>
/// <param name="text">組版対象の文字列。</param>
/// <param name="length">文字列の長さ。単位は UTF-16 コード単位。</param>
/// <param name="size">読みの文字サイズ。親文字の場合は本文書式を使う。</param>
/// <param name="reading">読みを組版するときは true。</param>
/// <param name="out">組版結果と寸法の格納先。</param>
/// <returns>
/// DirectWrite の処理結果。
/// </returns>
HRESULT TextLayout::PlainLine(const wchar_t* text, UINT32 length, float size, bool reading, RubyRun& out) const
{
    const LineMetrics metrics = reading ? MeasureFontLine(fontMetrics_, size) : bodyLine_;
    const float cross = reading ? metrics.height : pitch_;
    HRESULT status = CreatePlainLayout(text, length,
        vertical_ ? cross : InlineLimit(), vertical_ ? InlineLimit() : cross, out.layout.ReleaseAndGetAddressOf());
    if (SUCCEEDED(status)) status = out.layout->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    if (reading && SUCCEEDED(status)) {
        const DWRITE_TEXT_RANGE range = { 0, length };
        status = out.layout->SetFontSize(size, range);
        // タブ幅も文字サイズに合わせ、長いルビを縮めるときに固定幅が残らないようにする。
        if (SUCCEEDED(status)) status = out.layout->SetIncrementalTabStop(
            format_->GetIncrementalTabStop() * (size / format_->GetFontSize()));
        // 縦書きのルビは描画枠の左端に文字枠をそろえる。
        if (SUCCEEDED(status)) status = out.layout->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM,
            metrics.height, vertical_ ? cross - size / 2 : metrics.baseline);
    }
    if (SUCCEEDED(status) && !out.tateChuYoko.empty())
        status = LayoutTateChuYoko(out.layout.Get(), text, out.tateChuYoko);
    if (FAILED(status)) return status;
    out.frameTop = reading ? (std::max)(0.0f, metrics.baseline - emTop_ * size) : 0.0f;
    out.size = size;
    if (vertical_) {
        // 縦方向の送りはクラスター単位で取得し、明示された親文字末尾の空白も含める。
        UINT32 count = 0;
        status = out.layout->GetClusterMetrics(NULL, 0, &count);
        if (status != E_NOT_SUFFICIENT_BUFFER && FAILED(status)) return status;
        std::vector<DWRITE_CLUSTER_METRICS> clusters(count);
        status = out.layout->GetClusterMetrics(clusters.data(), count, &count);
        if (FAILED(status)) return status;
        out.advance = 0;
        for (const DWRITE_CLUSTER_METRICS& cluster : clusters) out.advance += cluster.width;
        return S_OK;
    }
    DWRITE_TEXT_METRICS textMetrics = {};
    status = out.layout->GetMetrics(&textMetrics);
    if (SUCCEEDED(status)) out.advance = textMetrics.widthIncludingTrailingWhitespace;
    return status;
}

/// <summary>
/// 親文字より短い複数文字の和文ルビを、両端と字間のアキが 1:2:1 になるように配置する。
/// </summary>
/// <param name="reading">字間調整の対象となる読み。</param>
/// <param name="out">親文字と読みの組版を持つ組。調整後の読みの送り量も更新する。</param>
/// <returns>
/// DirectWrite の処理結果。
/// </returns>
HRESULT TextLayout::DistributeRuby(const std::wstring& reading, RubyPlacement& out) const
{
    // 欧文を含む読みは、元の字間を保って中央に置く。
    RubyScript script = RubyScript::Other;
    for (size_t offset = 0; offset < reading.size();) {
        script = RubyCharacter(NextCodePoint(reading, offset), script);
        if (script != RubyScript::Han && script != RubyScript::Hiragana && script != RubyScript::Katakana)
            return S_OK;
    }
    UINT32 count = 0;
    const HRESULT buffer = out.reading.layout->GetClusterMetrics(NULL, 0, &count);
    if (buffer != E_NOT_SUFFICIENT_BUFFER && FAILED(buffer)) return buffer;
    if (count <= 1) return S_OK;

    ComPtr<IDWriteTextLayout1> layout;
    HRESULT status = out.reading.layout.As(&layout);
    if (FAILED(status)) return status;
    // 各文字枠の前後に半分ずつ加えると、両端と字間のアキが 1:2:1 になる。
    const float halfGap = (out.base.advance - out.reading.advance) / (2.0f * count);
    const DWRITE_TEXT_RANGE range = { 0, static_cast<UINT32>(reading.size()) };
    status = layout->SetCharacterSpacing(halfGap, halfGap, 0, range);
    if (SUCCEEDED(status)) out.reading.advance = out.base.advance;
    return status;
}

HRESULT TextLayout::Paragraph(const Document& document, UINT32 start, UINT32 length, PlainParagraph& out) const
{
    const std::wstring& text = PlainText(document);
    const UINT32 stop = start + length;
    auto span = std::lower_bound(document.ruby.begin(), document.ruby.end(), start,
        [](const RubySpan& candidate, UINT32 position) { return candidate.start < position; });
    std::wstring shaped;
    const wchar_t* body = text.c_str() + start;
    // ルビ枠で前後の文字が消える前に判定し、描画用文字列の位置に写す。
    const auto appendBody = [&](UINT32 begin, UINT32 end) {
        if (tateChuYokoFormat_) FindTateChuYoko(text, begin, end, static_cast<UINT32>(shaped.size()), out.tateChuYoko);
        shaped.append(text, begin, end - begin);
    };
    if (span != document.ruby.end() && span->start < stop) {
        UINT32 position = start;
        for (; span != document.ruby.end() && span->start < stop; ++span) {
            appendBody(position, span->start);
            RubyPlacement placement = {};
            placement.position = static_cast<UINT32>(shaped.size());
            const UINT32 spanEnd = span->start + span->length;
            if (tateChuYokoFormat_) FindTateChuYoko(text, span->start, spanEnd, 0, placement.base.tateChuYoko);
            HRESULT status = PlainLine(text.c_str() + span->start, span->length, 0, false, placement.base);
            if (FAILED(status)) return status;
            if (placement.base.advance > InlineLimit()) {
                appendBody(span->start, spanEnd);
                shaped.push_back(L'（');
                shaped.append(span->reading);
                shaped.push_back(L'）');
            } else {
                float size = rubySize_;
                for (;;) {
                    status = PlainLine(span->reading.c_str(), static_cast<UINT32>(span->reading.size()),
                        size, true, placement.reading);
                    if (FAILED(status)) return status;
                    if (placement.reading.advance <= InlineLimit()) break;
                    // 描画時の丸めを考慮し、次の測定で同じ寸法が返っても縮小を進める。
                    const float smaller = size * (std::min)(0.99f, InlineLimit() / placement.reading.advance);
                    if (smaller <= 0.0f || smaller >= size) return E_INVALIDARG;
                    size = smaller;
                }
                if (placement.reading.advance < placement.base.advance) {
                    status = DistributeRuby(span->reading, placement);
                    if (FAILED(status)) return status;
                }
                placement.advance = (std::max)(placement.base.advance, placement.reading.advance);
                shaped.push_back(L'\ufffc');
                out.ruby.push_back(std::move(placement));
            }
            position = spanEnd;
        }
        appendBody(position, stop);
        body = shaped.c_str();
        length = static_cast<UINT32>(shaped.size());
    } else if (tateChuYokoFormat_) {
        FindTateChuYoko(text, start, stop, 0, out.tateChuYoko);
    }

    HRESULT status = CreatePlainLayout(body, length,
        vertical_ ? pitch_ : width_, vertical_ ? bodyHeight_ : 1.0f, out.text.GetAddressOf());
    if (FAILED(status)) return status;
    for (const RubyPlacement& placement : out.ruby) {
        const DWRITE_TEXT_RANGE range = { placement.position, 1 };
        status = SetPlainSlot(out.text.Get(), range, placement.advance, bodyLine_.height);
        if (FAILED(status)) return status;
    }
    if (!out.tateChuYoko.empty()) {
        status = LayoutTateChuYoko(out.text.Get(), body, out.tateChuYoko);
        if (FAILED(status)) return status;
    }
    DWRITE_TEXT_METRICS metrics = {};
    status = out.text->GetMetrics(&metrics);
    if (FAILED(status)) return status;
    out.lineCount = metrics.lineCount;
    if (out.ruby.empty() && out.tateChuYoko.empty()) return S_OK;

    std::vector<DWRITE_LINE_METRICS> lines(out.lineCount);
    UINT32 count = 0;
    status = out.text->GetLineMetrics(lines.data(), out.lineCount, &count);
    if (FAILED(status)) return status;
    SetPlainLineNumbers(lines, out.ruby);
    SetPlainLineNumbers(lines, out.tateChuYoko);
    return S_OK;
}

/// <summary>
/// インラインコードの両端に余白を入れ、その幅を折り返しにも反映する。
/// </summary>
/// <param name="layout">文字書式とインラインコードの範囲を設定済みの組版。</param>
/// <param name="padding">両端の余白。単位はピクセル。</param>
/// <returns>
/// 成功時は S_OK、文字範囲を取得・設定できない場合は対応する HRESULT。
/// </returns>
HRESULT PadInlineCode(const MarkdownTextLayout& layout, float padding)
{
    ComPtr<IDWriteTextLayout1> text;
    HRESULT status = layout.text.As(&text);
    if (FAILED(status)) return status;

    UINT32 count = 0;
    status = text->GetClusterMetrics(NULL, 0, &count);
    if (status != HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER)) return status;
    // GetClusterMetrics はバッファ不足の場合に必要な要素数を返す。
#pragma warning(suppress: 6102)
    std::vector<DWRITE_CLUSTER_METRICS> clusters(count);
    status = text->GetClusterMetrics(clusters.data(), count, &count);
    if (FAILED(status)) return status;

    UINT32 cluster = 0, position = 0;
    for (size_t i = 0; i < layout.inlineCode.size(); ++i) {
        const DWRITE_TEXT_RANGE& range = layout.inlineCode[i];
        const UINT32 end = range.startPosition + range.length;
        while (position + clusters[cluster].length <= range.startPosition)
            position += clusters[cluster++].length;
        const DWRITE_TEXT_RANGE first = { position, clusters[cluster].length };
        while (position + clusters[cluster].length < end)
            position += clusters[cluster++].length;
        const DWRITE_TEXT_RANGE last = { position, clusters[cluster].length };
        if (first.startPosition == last.startPosition) {
            status = text->SetCharacterSpacing(padding, padding, 0.0f, first);
        } else {
            status = text->SetCharacterSpacing(padding, 0.0f, 0.0f, first);
            if (SUCCEEDED(status)) status = text->SetCharacterSpacing(0.0f, padding, 0.0f, last);
        }
        if (FAILED(status)) return status;
    }
    return S_OK;
}


/// <summary>
/// Markdown の書式を適用してから組版し、ブロック内の行高を決める。
/// </summary>
/// <param name="block">描画する Markdown ブロック。</param>
/// <param name="settings">フォントサイズ、ウェイトなどの文書設定。</param>
/// <param name="out">フォーマット後の行高、インデント、書式の格納先。</param>
/// <param name="linkBrush">描画時のリンク色。改ページ時は NULL。</param>
/// <returns>
/// 成功時は S_OK、失敗時は DirectWrite の HRESULT。
/// </returns>
HRESULT TextLayout::Markdown(const MarkdownBlock& block, const Settings& settings, MarkdownLayout& out,
                             ID2D1Brush* linkBrush) const
{
    const float size = static_cast<float>(settings.fontSize);
    const float listIndent = block.listDepth * listStep_;
    const float quoteIndent = block.quoteDepth * quoteStep_;
    const float availableIndent = (std::max)(0.0f, width_ / 2.0f - listIndent - quoteIndent);
    float markerWidth = 0.0f;
    if (!block.marker.empty()) {
        HRESULT status = factory_->CreateTextLayout(block.marker.c_str(), static_cast<UINT32>(block.marker.size()),
            format_.Get(), width_, 1.0f, out.marker.GetAddressOf());
        DWRITE_TEXT_METRICS metrics = {};
        if (SUCCEEDED(status)) status = out.marker->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_DEFAULT, 0.0f, 0.0f);
        if (SUCCEEDED(status)) status = out.marker->GetMetrics(&metrics);
        if (FAILED(status)) return status;
        markerWidth = metrics.width;
    }
    if (block.task != MarkdownTask::None) {
        out.taskOffset = markerWidth > 0.0f ? markerWidth + size * 0.25f : 0.0f;
        out.taskSize = (std::min)(std::ceil(size * 0.85f), (std::max)(0.0f, availableIndent - out.taskOffset));
        markerWidth = out.taskOffset + out.taskSize;
    }

    if (markerWidth > 0.0f) markerWidth += size * 0.3f;
    if (block.listDepth)
        markerWidth = (std::min)(availableIndent, (std::max)(listMarkerWidth_, markerWidth));
    out.markerIndent = quoteIndent + listIndent;
    out.textIndent = out.markerIndent + markerWidth;
    out.quoteStep = quoteStep_;
    if (block.type == MarkdownBlockType::Blank) {
        out.lineCount = block.blankLines;
        out.lineHeight = bodyLineHeight_;
        return S_OK;
    }
    if (block.type == MarkdownBlockType::Code)
        out.paddingX = (std::min)(std::ceil(size), (width_ - out.textIndent) / 4.0f);
    if (block.heading == 1 || block.heading == 2)
        out.headingRuleSpace = std::ceil(size * 0.35f) + 1.0f;

    if (block.type == MarkdownBlockType::TableRow) {
        out.cellWidth = (width_ - out.textIndent) / block.cells.size();
        out.paddingX = (std::min)(std::ceil(size * 0.35f), out.cellWidth / 4.0f);
        out.cells.resize(block.cells.size());
        float descent = 0.0f;
        for (size_t i = 0; i < block.cells.size(); ++i) {
            const MarkdownCell& cell = block.cells[i];
            MarkdownTextLayout& layout = out.cells[i];
            const HRESULT status = FormatMarkdownText(block, cell, settings, out.cellWidth - 2.0f * out.paddingX,
                                                       layout, linkBrush);
            if (FAILED(status)) return status;
            out.lineCount = (std::max)(out.lineCount, layout.lineCount);
            out.baseline = (std::max)(out.baseline, layout.baseline);
            descent = (std::max)(descent, layout.lineHeight - layout.baseline);
        }
        out.lineHeight = std::ceil(out.baseline + descent);
        for (size_t i = 0; i < out.cells.size(); ++i) {
            MarkdownTextLayout& layout = out.cells[i];
            layout.lineHeight = out.lineHeight;
            layout.baseline = out.baseline;
            HRESULT status = layout.text->SetTextAlignment(block.cells[i].alignment);
            if (SUCCEEDED(status))
                status = layout.text->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM, out.lineHeight, out.baseline);
            if (FAILED(status)) return status;
        }
    } else {
        const HRESULT status = FormatMarkdownText(block, block, settings, width_ - out.textIndent - 2.0f * out.paddingX,
                                                   out, linkBrush);
        if (FAILED(status)) return status;
    }

    const float available = std::floor((bodyHeight_ - out.lineHeight - out.headingRuleSpace) / 2.0f);
    if (block.type == MarkdownBlockType::Code)
        out.paddingY = (std::max)(0.0f, (std::min)(std::ceil(size * 0.65f), available));
    if (block.type == MarkdownBlockType::TableRow)
        out.paddingY = (std::max)(0.0f, (std::min)(std::ceil(size * 0.2f), available));
    return S_OK;
}

/// <summary>
/// 本文またはセルに文字書式を適用して折り返し、描画行の寸法を取得する。
/// </summary>
/// <param name="block">見出しレベルやコード・表見出しの種類を持つブロック。</param>
/// <param name="content">組版する文字列とインライン書式。</param>
/// <param name="settings">フォントの文書設定。</param>
/// <param name="textWidth">文字列の折り返し幅。</param>
/// <param name="out">組版結果の格納先。</param>
/// <param name="linkBrush">描画時のリンク色。改ページ時は NULL。</param>
/// <returns>成功時は S_OK、組版に失敗した場合は対応する HRESULT。</returns>
HRESULT TextLayout::FormatMarkdownText(const MarkdownBlock& block, const MarkdownText& content, const Settings& settings,
                                       float textWidth, MarkdownTextLayout& out, ID2D1Brush* linkBrush) const
{
    const float size = static_cast<float>(settings.fontSize);
    const wchar_t* text = content.text.empty() ? L" " : content.text.c_str();
    const UINT32 length = content.text.empty() ? 1U : static_cast<UINT32>(content.text.size());
    HRESULT status = factory_->CreateTextLayout(text, length, format_.Get(), textWidth,
                                                1.0f, out.text.GetAddressOf());
    if (FAILED(status)) return status;
    status = out.text->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_DEFAULT, 0.0f, 0.0f);
    const DWRITE_TEXT_RANGE all = { 0, length };
    const DWRITE_FONT_WEIGHT bold = static_cast<DWRITE_FONT_WEIGHT>(
        (std::max)(settings.fontWeight, static_cast<int>(DWRITE_FONT_WEIGHT_BOLD)));
    if (SUCCEEDED(status) && block.type == MarkdownBlockType::Heading) {
        const float scales[] = { 1.8f, 1.55f, 1.35f, 1.2f, 1.1f, 1.0f };
        status = out.text->SetFontSize(size * scales[block.heading - 1], all);
        if (SUCCEEDED(status)) status = out.text->SetFontWeight(bold, all);
    }
    if (SUCCEEDED(status) && block.type == MarkdownBlockType::Code)
        status = out.text->SetFontFamilyName(L"Consolas", all);
    if (SUCCEEDED(status) && block.tableHeader)
        status = out.text->SetFontWeight(bold, all);

    for (size_t i = 0; SUCCEEDED(status) && i < content.spans.size(); ++i) {
        const MarkdownSpan& span = content.spans[i];
        if (span.style & MarkdownBold) status = out.text->SetFontWeight(bold, span.range);
        if (SUCCEEDED(status) && (span.style & MarkdownItalic))
            status = out.text->SetFontStyle(DWRITE_FONT_STYLE_ITALIC, span.range);
        if (SUCCEEDED(status) && (span.style & MarkdownMonospace)) {
            status = out.text->SetFontFamilyName(L"Consolas", span.range);
            out.inlineCode.push_back(span.range);
        }
        if (SUCCEEDED(status) && (span.style & MarkdownLink)) {
            status = out.text->SetUnderline(TRUE, span.range);
            if (SUCCEEDED(status) && linkBrush) status = out.text->SetDrawingEffect(linkBrush, span.range);
        }
        if (SUCCEEDED(status) && (span.style & MarkdownStrikethrough))
            status = out.text->SetStrikethrough(TRUE, span.range);
    }
    if (SUCCEEDED(status) && !out.inlineCode.empty()) {
        const float padding = (std::min)(std::ceil(size * 0.18f), textWidth / 8.0f);
        status = PadInlineCode(out, padding);
    }
    const float ruleSpace = block.heading == 1 || block.heading == 2 ? std::ceil(size * 0.35f) + 1.0f : 0.0f;
    const float textReserve = block.heading ? bodyLineHeight_ * 1.8f : bodyLineHeight_;
    const float imageHeight = (std::max)(1.0f, bodyHeight_ - ruleSpace - textReserve);
    for (size_t i = 0; SUCCEEDED(status) && i < content.images.size(); ++i) {
        const MarkdownImage& image = content.images[i];
        const MarkdownBitmap& bitmap = *image.bitmap;
        const float scale = (std::min)(1.0f, (std::min)(textWidth / bitmap.width, imageHeight / bitmap.height));
        const MarkdownImageLayout placement = { &bitmap, image.position, 0, bitmap.width * scale, bitmap.height * scale, 0.0f };
        const ComPtr<InlineSlot> slot = Microsoft::WRL::Make<InlineSlot>(placement.width, placement.height, placement.height,
            FALSE, DWRITE_BREAK_CONDITION_CAN_BREAK);
        if (!slot) return E_OUTOFMEMORY;
        const DWRITE_TEXT_RANGE range = { image.position, 1 };
        status = out.text->SetInlineObject(slot.Get(), range);
        out.images.push_back(placement);
    }
    DWRITE_TEXT_METRICS metrics = {};
    if (SUCCEEDED(status)) status = out.text->GetMetrics(&metrics);
    if (FAILED(status)) return status;
    std::vector<DWRITE_LINE_METRICS> lines(metrics.lineCount);
    status = out.text->GetLineMetrics(lines.data(), metrics.lineCount, &out.lineCount);
    if (FAILED(status)) return status;

    // 画像のある段落では、画像を置いた行だけの行高を拡げる。表のセルは行高を揃える。
    const bool variable = !out.images.empty() && block.type != MarkdownBlockType::TableRow;
    if (variable) out.lineTops.push_back(0.0f);
    UINT32 end = 0;
    size_t imageIndex = 0;
    // ブロック内の最大アセント・ディセントから、Markdown の行高を決める。
    float ascent = 0.0f, descent = 0.0f;
    for (UINT32 i = 0; i < out.lineCount; ++i) {
        end += lines[i].length;
        while (imageIndex < out.images.size() && out.images[imageIndex].position < end) {
            out.images[imageIndex].line = i;
            out.images[imageIndex].baseline = lines[i].baseline;
            ++imageIndex;
        }
        if (variable) out.lineTops.push_back(out.lineTops.back() + lines[i].height);
        ascent = (std::max)(ascent, lines[i].baseline);
        descent = (std::max)(descent, lines[i].height - lines[i].baseline);
    }
    out.lineHeight = std::ceil(ascent + descent);
    if (variable) return S_OK;
    const float available = std::floor((bodyHeight_ - out.lineHeight - ruleSpace) / 2.0f);
    if (!out.inlineCode.empty())
        out.inlinePaddingY = (std::max)(0.0f, (std::min)(std::ceil(size * 0.14f), available));

    out.lineHeight += 2.0f * out.inlinePaddingY;
    out.baseline = ascent + out.inlinePaddingY;
    return out.text->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM, out.lineHeight,
                                     out.baseline);
}

HRESULT TextLayout::PageNumber(const Document& document, size_t index,
                               ComPtr<IDWriteTextLayout>& layout) const
{
    if (!numberLine_.height) return S_OK;
    const Settings& settings = document.settings;
    const std::wstring label = FormatPageNumber(settings.pageNumberFormat, index + 1,
                                                document.boundaries.size() - 1);
    ComPtr<IDWriteFontCollection> collection;
    HRESULT status = format_->GetFontCollection(collection.GetAddressOf());
    if (FAILED(status)) return status;

    ComPtr<IDWriteTextFormat> numberFormat;
    status = factory_->CreateTextFormat(document.font.c_str(), collection.Get(), format_->GetFontWeight(),
        format_->GetFontStyle(), format_->GetFontStretch(), static_cast<float>(PageNumberSize(settings)),
        L"ja-jp", numberFormat.GetAddressOf());
    if (SUCCEEDED(status)) status = numberFormat->SetTextAlignment(NumberAlignment(settings.pageNumberPosition));
    if (SUCCEEDED(status)) status = numberFormat->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    if (SUCCEEDED(status)) status = numberFormat->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM,
                                                                 numberLine_.height, numberLine_.baseline);
    // 長いラベルを横方向に省略し、改ページ時に確保した高さは変えない。
    ComPtr<IDWriteInlineObject> ellipsis;
    if (SUCCEEDED(status)) status = factory_->CreateEllipsisTrimmingSign(numberFormat.Get(), ellipsis.GetAddressOf());
    const DWRITE_TRIMMING trimming = { DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0 };
    if (SUCCEEDED(status)) status = numberFormat->SetTrimming(&trimming, ellipsis.Get());
    if (FAILED(status)) return status;
    return factory_->CreateTextLayout(label.c_str(), static_cast<UINT32>(label.size()), numberFormat.Get(),
                                      width_, numberLine_.height, layout.GetAddressOf());
}

HRESULT TextLayout::ApplyTextRendering(const Settings& settings, ID2D1RenderTarget* target) const
{
    ComPtr<IDWriteRenderingParams> defaults;
    HRESULT status = factory_->CreateRenderingParams(defaults.GetAddressOf());
    if (FAILED(status)) return status;

    const float gamma = settings.gamma > 0 ? settings.gamma : defaults->GetGamma();
    const float contrast = settings.enhancedContrast >= 0
        ? settings.enhancedContrast : defaults->GetEnhancedContrast();
    const bool clearType = UsesClearType(settings);
    const float level = clearType ? settings.clearTypeLevel : 0.0f;
    const DWRITE_PIXEL_GEOMETRY geometry = clearType ? DWRITE_PIXEL_GEOMETRY_RGB : DWRITE_PIXEL_GEOMETRY_FLAT;
    ComPtr<IDWriteRenderingParams1> rendering;
    status = factory_->CreateCustomRenderingParams(gamma, contrast,
        settings.grayscaleContrast, level, geometry, settings.renderingMode, rendering.GetAddressOf());
    if (SUCCEEDED(status)) {
        D2D1_TEXT_ANTIALIAS_MODE antialiasing = D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE;
        if (clearType) antialiasing = D2D1_TEXT_ANTIALIAS_MODE_CLEARTYPE;
        if (settings.renderingMode == DWRITE_RENDERING_MODE_ALIASED) antialiasing = D2D1_TEXT_ANTIALIAS_MODE_ALIASED;
        target->SetTextAntialiasMode(antialiasing);
        target->SetTextRenderingParams(rendering.Get());
    }
    return status;
}

/// <summary>
/// 次の LF を探す。最後の段落では文書の長さを返す。
/// </summary>
/// <param name="text">LF に改行を統一した UTF-16 本文。</param>
/// <param name="start">段落の先頭のコード単位位置。</param>
/// <returns>
/// 次の LF の位置。LF がなければ文字列の長さ。
/// </returns>
UINT32 ParagraphEnd(const std::wstring& text, UINT32 start)
{
    const size_t newline = text.find(L'\n', start);
    return static_cast<UINT32>(newline == std::wstring::npos ? text.size() : newline);
}

/// <summary>
/// 次に段落が続く場合は、段落区切りを読み飛ばす。
/// </summary>
/// <param name="text">LF に改行を統一した UTF-16 本文。</param>
/// <param name="end">段落を終える LF の位置、または文字列の長さ。</param>
/// <returns>
/// 次の段落の先頭位置。末尾に達していれば文字列の長さ。
/// </returns>
UINT32 NextParagraph(const std::wstring& text, UINT32 end)
{
    return end == text.size() ? end : end + 1;
}

/// <summary>
/// 組版と描画のエラーを Susie の戻り値に変換する。
/// </summary>
/// <param name="status">組版または描画の HRESULT。</param>
/// <returns>
/// 対応する Susie の戻り値。
/// </returns>
Result LayoutResult(HRESULT status)
{
    if (SUCCEEDED(status)) return Success;
    if (status == E_OUTOFMEMORY) return OutOfMemory;
    if (status == E_INVALIDARG) return InvalidData;
    return InternalError;
}

/// <summary>
/// 無圧縮のボトムアップ BMP のファイルヘッダーと情報ヘッダーを書き込む。
/// </summary>
/// <param name="s">ページ幅と高さを含む設定。</param>
/// <param name="output">BMP ヘッダーを書き込むバッファ。</param>
void WriteHeaders(const Settings& s, BYTE* output)
{
    BITMAPFILEHEADER fileHeader = {};
    fileHeader.bfType = 0x4d42;
    fileHeader.bfSize = BitmapSize(s);
    fileHeader.bfOffBits = kPixelOffset;
    memcpy(output, &fileHeader, sizeof(fileHeader));

    BITMAPINFOHEADER infoHeader = {};
    infoHeader.biSize = sizeof(infoHeader);
    infoHeader.biWidth = s.width;
    infoHeader.biHeight = s.height;
    infoHeader.biPlanes = 1;
    infoHeader.biBitCount = 24;
    infoHeader.biCompression = BI_RGB;
    infoHeader.biSizeImage = BitmapStride(s) * s.height;
    memcpy(output + sizeof(fileHeader), &infoHeader, sizeof(infoHeader));
}

/// <summary>
/// WIC の上から下へ並ぶ32ビットの行を、行末を埋めた下から上へ並ぶ24ビットの BMP に変換する。
/// </summary>
/// <param name="bitmap">WIC の描画済みビットマップ。</param>
/// <param name="s">ページ幅と高さを含む設定。</param>
/// <param name="output">BMP の先頭を指すバッファ。ヘッダーの後ろに画素を書き込む。</param>
/// <returns>
/// 成功時は S_OK、読み込みや検証に失敗した場合は対応する HRESULT。
/// </returns>
HRESULT CopyPixels(IWICBitmap* bitmap, const Settings& s, BYTE* output)
{
    ComPtr<IWICBitmapLock> lock;
    WICRect area = { 0, 0, s.width, s.height };
    HRESULT status = bitmap->Lock(&area, WICBitmapLockRead, lock.GetAddressOf());
    if (FAILED(status)) return status;
    UINT sourceStride = 0, size = 0;
    BYTE* source = NULL;
    status = lock->GetStride(&sourceStride);
    if (SUCCEEDED(status)) status = lock->GetDataPointer(&size, &source);
    if (FAILED(status)) return status;

    // 最終行の読み取りが WIC から渡されたバッファ内に収まることを確認する。
    const DWORD sourceRowBytes = s.width * 4;
    if (!source || sourceStride < sourceRowBytes ||
        static_cast<ULONGLONG>(sourceStride) * (s.height - 1) + sourceRowBytes > size) return E_FAIL;

    const DWORD destinationStride = BitmapStride(s);
    // 各ピクセルの4バイト目を除きながら、行の順序を逆にする。
    for (int y = 0; y < s.height; ++y) {
        const BYTE* pixel = source + static_cast<size_t>(y) * sourceStride;
        BYTE* out = output + static_cast<size_t>(s.height - 1 - y) * destinationStride;
        for (int x = 0; x < s.width; ++x, pixel += 4, out += 3) {
            out[0] = pixel[0];
            out[1] = pixel[1];
            out[2] = pixel[2];
        }
        memset(out, 0, destinationStride - s.width * 3);
    }
    return S_OK;
}

/// <summary>
/// 空行を挟まないブロック同士に付ける Markdown の間隔を返す。
/// </summary>
/// <param name="document">文書設定と Markdown ブロックを持つ文書。</param>
/// <param name="index">間隔を置いた後に描画するブロックの番号。</param>
/// <returns>
/// 同じページ内の直前のブロックとの間隔。単位はピクセル。
/// </returns>
float MarkdownBlockGap(const Document& document, UINT32 index)
{
    if (index == 0) return 0.0f;
    const MarkdownBlockType previous = document.markdownBlocks[index - 1].type;
    const MarkdownBlockType current = document.markdownBlocks[index].type;
    if (previous == MarkdownBlockType::Blank || current == MarkdownBlockType::Blank) return 0.0f;
    if (previous == MarkdownBlockType::TableRow && current == MarkdownBlockType::TableRow &&
        !document.markdownBlocks[index].tableHeader) return 0.0f;

    // 空行がない箇所でも、コードブロックの前後は背景と周囲の本文を離す。
    const float scale = previous == MarkdownBlockType::Code || current == MarkdownBlockType::Code ? 0.3f : 0.16f;
    return std::ceil(static_cast<float>(document.settings.fontSize) * scale);
}

/// <summary>
/// 表示行、コードの余白、見出しの罫線を収めてページの開始位置を記録する。
/// </summary>
/// <param name="document">解析済みの Markdown 文書。</param>
/// <param name="engine">文書のフォントとページ寸法で初期化済みの TextLayout。</param>
/// <param name="boundaries">最初の開始位置を含む、ページ境界の格納先。</param>
/// <returns>
/// 成功時は S_OK、組版に失敗した場合は対応する HRESULT。
/// </returns>
HRESULT MarkdownBoundaries(const Document& document, const TextLayout& engine, std::vector<Cursor>& boundaries)
{
    float used = 0.0f;
    for (UINT32 index = 0; index < document.markdownBlocks.size(); ++index) {
        MarkdownLayout block = {};
        const HRESULT status = engine.Markdown(document.markdownBlocks[index], document.settings, block);
        if (FAILED(status)) return status;
        if (block.lineHeight <= 0.0f) return E_INVALIDARG;

        UINT32 first = 0;
        while (first < block.lineCount) {
            const float gap = used > 0.0f && first == 0 ? MarkdownBlockGap(document, index) : 0.0f;
            UINT32 last = first;
            while (last < block.lineCount && used + gap + block.Height(first, last + 1) <= engine.BodyHeight())
                ++last;

            if (last == first) {
                if (used == 0.0f) return E_INVALIDARG;
                const Cursor next = { index, first };
                boundaries.push_back(next);
                used = 0.0f;
            } else {
                used += gap + block.Height(first, last);
                first = last;
            }
        }
    }
    const Cursor end = { static_cast<UINT32>(document.markdownBlocks.size()), 0 };
    boundaries.push_back(end);
    return S_OK;
}

/// <summary>
/// インラインコードの背景を、折り返し後の文字範囲ごとに描く。
/// </summary>
/// <param name="layout">折り返し後の組版とインラインコードの文字範囲。</param>
/// <param name="x">組版の描画原点の X 座標。</param>
/// <param name="y">組版の描画原点の Y 座標。</param>
/// <param name="target">描画先。</param>
/// <param name="brush">コードの背景色で塗るブラシ。</param>
/// <returns>
/// 成功時は S_OK、背景の画素範囲を取得できない場合は対応する HRESULT。
/// </returns>
HRESULT DrawMarkdownInlineCode(const MarkdownTextLayout& layout, float x, float y,
                               ID2D1RenderTarget* target, ID2D1SolidColorBrush* brush)
{
    std::vector<DWRITE_HIT_TEST_METRICS> boxes;
    const float rowGap = layout.inlinePaddingY >= 2.0f ? 1.0f : 0.0f;
    for (size_t i = 0; i < layout.inlineCode.size(); ++i) {
        const DWRITE_TEXT_RANGE& range = layout.inlineCode[i];

        UINT32 count = 0;
        HRESULT status = layout.text->HitTestTextRange(range.startPosition, range.length, x, y,
                                                boxes.data(), static_cast<UINT32>(boxes.size()), &count);
        if (status == HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER)) {
            // HitTestTextRange はバッファ不足の場合に必要な要素数を返す。
#pragma warning(suppress: 6102)
            boxes.resize(count);
            status = layout.text->HitTestTextRange(range.startPosition, range.length, x, y,
                                            boxes.data(), static_cast<UINT32>(boxes.size()), &count);
        }
        if (FAILED(status)) return status;

        for (UINT32 j = 0; j < count; ++j) {
            const DWRITE_HIT_TEST_METRICS& box = boxes[j];
            if (box.width <= 0.0f) continue;
            // ヒット領域の縦寸法で切らず、ディセントと余白を含む表示行まで塗る。
            const float middle = (std::max)(0.0f, box.top + box.height / 2.0f - y);
            UINT32 row = static_cast<UINT32>(middle / layout.lineHeight);
            if (!layout.lineTops.empty())
                row = static_cast<UINT32>(std::upper_bound(layout.lineTops.begin(), layout.lineTops.end(), middle) -
                                           layout.lineTops.begin() - 1);
            row = (std::min)(row, layout.lineCount - 1);
            target->FillRectangle(D2D1::RectF(box.left, y + layout.LineTop(row) + rowGap, box.left + box.width,
                                             y + layout.LineTop(row + 1) - rowGap), brush);
        }
    }
    return S_OK;
}

/// <summary>
/// 本文やセルの文字と画像、インラインコードの背景を描く。呼び出し側で描画範囲をクリップする。
/// </summary>
/// <param name="layout">描画する文字の組版結果。</param>
/// <param name="x">文字列の左端。</param>
/// <param name="y">レイアウト全体の上端。</param>
/// <param name="first">ページに含まれる最初の表示行。</param>
/// <param name="last">ページに含まれる最後の表示行の次の番号。</param>
/// <param name="target">描画先。</param>
/// <param name="brush">文字色のブラシ。</param>
/// <param name="codeBrush">コードの背景色のブラシ。</param>
/// <returns>成功時は S_OK、背景の画素範囲を取得できない場合は対応する HRESULT。</returns>
HRESULT DrawMarkdownText(const MarkdownTextLayout& layout, float x, float y, UINT32 first, UINT32 last,
                         ID2D1RenderTarget* target,
                         ID2D1SolidColorBrush* brush, ID2D1SolidColorBrush* codeBrush)
{
    if (!layout.inlineCode.empty()) {
        const HRESULT status = DrawMarkdownInlineCode(layout, x, y, target, codeBrush);
        if (FAILED(status)) return status;
    }
    target->DrawTextLayout(D2D1::Point2F(x, y), layout.text.Get(), brush, D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
    for (size_t i = 0; i < layout.images.size(); ++i) {
        const MarkdownImageLayout& image = layout.images[i];
        if (image.line < first || image.line >= last) continue;
        DWRITE_HIT_TEST_METRICS hit = {};
        float hitX, hitY;
        HRESULT status = layout.text->HitTestTextPosition(image.position, FALSE, &hitX, &hitY, &hit);
        if (FAILED(status)) return status;
        const MarkdownBitmap& bitmap = *image.bitmap;
        const D2D1_BITMAP_PROPERTIES properties = D2D1::BitmapProperties(
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96.0f, 96.0f);
        ComPtr<ID2D1Bitmap> source;
        status = target->CreateBitmap(D2D1::SizeU(bitmap.width, bitmap.height), bitmap.pixels.data(),
                                      bitmap.width * 4, properties, source.GetAddressOf());
        if (FAILED(status)) return status;
        float left = x + hit.left;
        const float baseline = layout.lineTops.empty() ? layout.baseline : image.baseline;
        float bottom = y + layout.LineTop(image.line) + baseline;
        // 等倍の画像は画素境界に合わせ、透明境界のにじみを防ぐ。
        if (image.width == bitmap.width && image.height == bitmap.height) {
            left = std::round(left);
            bottom = std::round(bottom);
        }
        target->DrawBitmap(source.Get(), D2D1::RectF(left, bottom - image.height, left + image.width, bottom));
    }
    return S_OK;
}

/// <summary>
/// 共通の寸法でチェック欄を描き、チェック済みの場合は内側にチェックマークを加える。
/// </summary>
/// <param name="x">チェック欄の左端。</param>
/// <param name="y">チェック欄の上端。</param>
/// <param name="size">チェック欄の一辺。</param>
/// <param name="task">チェック欄の状態。</param>
/// <param name="target">描画先。</param>
/// <param name="brush">枠線とチェックマークの色。</param>
void DrawMarkdownTask(float x, float y, float size, MarkdownTask task, ID2D1RenderTarget* target,
                      ID2D1SolidColorBrush* brush)
{
    const float stroke = (std::min)((std::max)(1.0f, size * 0.09f), size / 4.0f);
    const float inset = stroke / 2.0f;
    target->DrawRectangle(D2D1::RectF(x + inset, y + inset, x + size - inset, y + size - inset), brush, stroke);
    if (task == MarkdownTask::Checked) {
        const D2D1_POINT_2F middle = D2D1::Point2F(x + size * 0.43f, y + size * 0.70f);
        target->DrawLine(D2D1::Point2F(x + size * 0.22f, y + size * 0.50f), middle, brush, stroke);
        target->DrawLine(middle, D2D1::Point2F(x + size * 0.78f, y + size * 0.31f), brush, stroke);
    }
}

/// <summary>
/// Markdown ページに入るブロックの行だけを描く。折り返しはブロック全体で決める。
/// </summary>
/// <param name="document">改ページ済みのMarkdown文書。</param>
/// <param name="engine">文書のフォントとページ寸法で初期化済みの TextLayout。</param>
/// <param name="begin">ページに含まれる最初の表示行。</param>
/// <param name="stop">ページ終了後の最初の表示行、または文書の終端。</param>
/// <param name="target">描画先。</param>
/// <param name="brush">文字色のブラシ。</param>
/// <returns>
/// 成功時は S_OK、組版に失敗した場合は対応する HRESULT。
/// </returns>
HRESULT DrawMarkdownBody(const Document& document, const TextLayout& engine, Cursor begin, Cursor stop,
                         ID2D1RenderTarget* target, ID2D1SolidColorBrush* brush)
{
    const Settings& settings = document.settings;
    const float left = static_cast<float>(settings.left);
    const float right = static_cast<float>(settings.width - settings.right);
    // 白地と黒文字では #F6F8FA。紙面色を変えた場合は文字色を少し混ぜて明暗に合わせる。
    const D2D1::ColorF paper(settings.backgroundColor), ink(settings.textColor);
    const D2D1::ColorF code(paper.r + (ink.r - paper.r) * (9.0f / 255.0f),
                            paper.g + (ink.g - paper.g) * (7.0f / 255.0f),
                            paper.b + (ink.b - paper.b) * (5.0f / 255.0f));
    const float brightness = 0.2126f * paper.r + 0.7152f * paper.g + 0.0722f * paper.b;
    const D2D1::ColorF link(brightness >= 0.5f ? 0x0969DA : 0x58A6FF);
    ComPtr<ID2D1SolidColorBrush> codeBrush, linkBrush;
    HRESULT status = target->CreateSolidColorBrush(code, codeBrush.GetAddressOf());
    if (SUCCEEDED(status)) status = target->CreateSolidColorBrush(link, linkBrush.GetAddressOf());
    if (FAILED(status)) return status;
    float y = engine.BodyTop();
    for (UINT32 index = begin.paragraph; index < stop.paragraph ||
         (index == stop.paragraph && stop.line != 0); ++index) {
        const MarkdownBlock& block = document.markdownBlocks[index];
        MarkdownLayout layout = {};
        status = engine.Markdown(block, settings, layout, linkBrush.Get());
        if (FAILED(status)) return status;

        const UINT32 first = index == begin.paragraph ? begin.line : 0;
        const UINT32 last = index == stop.paragraph ? stop.line : layout.lineCount;
        const float previousBottom = y;
        const bool hasPrevious = index != begin.paragraph;
        if (hasPrevious) y += MarkdownBlockGap(document, index);
        const float bottom = y + layout.Height(first, last);
        const float x = left + layout.textIndent;

        if (block.quoteDepth) {
            size_t alertIndex = 0;
            for (unsigned depth = 0; depth < block.quoteDepth; ++depth) {
                const float bar = left + (depth + 0.25f) * layout.quoteStep;
                if (alertIndex < block.admonitions.size() && block.admonitions[alertIndex].depth == depth + 1) {
                    // 同じ注意枠の中にあるブロック間の余白にも縦線を通す。
                    float top = y;
                    if (hasPrevious) {
                        const std::vector<MarkdownAdmonition>& previous = document.markdownBlocks[index - 1].admonitions;
                        if (alertIndex < previous.size() && previous[alertIndex].id == block.admonitions[alertIndex].id)
                            top = previousBottom;
                    }
                    ++alertIndex;
                    brush->SetOpacity(0.8f);
                    target->FillRectangle(D2D1::RectF(bar - 1.0f, std::floor(top), bar + 1.0f, std::floor(bottom)), brush);
                } else {
                    brush->SetOpacity(0.35f);
                    target->DrawLine(D2D1::Point2F(bar, y), D2D1::Point2F(bar, bottom), brush, 1.0f);
                }
            }
            brush->SetOpacity(1.0f);
        }
        if (block.type == MarkdownBlockType::Blank) {
            y = bottom;
            continue;
        }
        if (block.type == MarkdownBlockType::Code || block.tableHeader)
            target->FillRectangle(D2D1::RectF(x, y, right, bottom), codeBrush.Get());
        if (block.type == MarkdownBlockType::TableRow) {
            brush->SetOpacity(0.25f);
            if (block.tableHeader || index == begin.paragraph)
                target->FillRectangle(D2D1::RectF(x, y, right, y + 1.0f), brush);
            target->FillRectangle(D2D1::RectF(x, bottom - 1.0f, right, bottom), brush);
            const float stroke = (std::min)(1.0f, layout.cellWidth / 4.0f);
            for (size_t i = 0; i < layout.cells.size(); ++i) {
                const float edge = x + i * layout.cellWidth;
                target->FillRectangle(D2D1::RectF(edge, y, edge + stroke, bottom), brush);
            }
            target->FillRectangle(D2D1::RectF(right - stroke, y, right, bottom), brush);
            brush->SetOpacity(1.0f);
        }

        const float textTop = y + layout.paddingY;
        const float textBottom = textTop + layout.LineTop(last) - layout.LineTop(first);
        const float textX = x + layout.paddingX;
        const float origin = textTop - layout.LineTop(first);
        target->PushAxisAlignedClip(D2D1::RectF(left, textTop, right, textBottom), D2D1_ANTIALIAS_MODE_ALIASED);
        if (!first && (layout.marker || layout.taskSize > 0.0f)) {
            target->PushAxisAlignedClip(D2D1::RectF(left, textTop, x, textBottom), D2D1_ANTIALIAS_MODE_ALIASED);
            const float markerX = left + layout.markerIndent;
            if (layout.marker) {
                const D2D1_POINT_2F markerOrigin = D2D1::Point2F(markerX, textTop + layout.inlinePaddingY);
                target->DrawTextLayout(markerOrigin, layout.marker.Get(), brush);
            }
            if (layout.taskSize > 0.0f) {
                const float taskY = textTop + (layout.LineTop(1) - layout.taskSize) / 2.0f;
                DrawMarkdownTask(markerX + layout.taskOffset, taskY, layout.taskSize, block.task, target, brush);
            }
            target->PopAxisAlignedClip();
        }
        if (block.type == MarkdownBlockType::Rule) {
            const float middle = (textTop + textBottom) / 2.0f;
            target->DrawLine(D2D1::Point2F(x, middle), D2D1::Point2F(right, middle), brush, 1.0f);
        } else if (block.type == MarkdownBlockType::TableRow) {
            for (size_t i = 0; SUCCEEDED(status) && i < layout.cells.size(); ++i) {
                const MarkdownTextLayout& cell = layout.cells[i];
                if (first >= cell.lineCount) continue;
                const float cellLeft = x + i * layout.cellWidth;
                target->PushAxisAlignedClip(
                    D2D1::RectF(cellLeft, textTop, cellLeft + layout.cellWidth, textBottom),
                    D2D1_ANTIALIAS_MODE_ALIASED);
                status = DrawMarkdownText(cell, cellLeft + layout.paddingX, origin, first, last,
                                          target, brush, codeBrush.Get());
                target->PopAxisAlignedClip();
            }
        } else {
            status = DrawMarkdownText(layout, textX, origin, first, last, target, brush, codeBrush.Get());
        }
        target->PopAxisAlignedClip();
        if (FAILED(status)) return status;

        if (layout.headingRuleSpace > 0.0f && last == layout.lineCount) {
            brush->SetOpacity(0.22f);
            target->FillRectangle(D2D1::RectF(left, bottom - 1.0f, right, bottom), brush);
            brush->SetOpacity(1.0f);
        }
        y = bottom;
    }
    return S_OK;
}

/// <summary>
/// 対象ページに含まれる縦中横を、本文中に確保した枠の中央に描く。
/// </summary>
/// <param name="text">縦書き本文またはルビの親文字の組版。</param>
/// <param name="placements">描画対象の縦中横と位置の一覧。</param>
/// <param name="right">組版の最初の列の右端。</param>
/// <param name="top">組版の上端。</param>
/// <param name="pitch">隣り合う列の間の送り量。</param>
/// <param name="first">ページに含まれる最初の列の番号。</param>
/// <param name="last">ページに含まれる最後の列の次の番号。</param>
/// <param name="target">描画先。</param>
/// <param name="brush">文字色のブラシ。</param>
/// <returns>
/// 描画位置の取得に失敗した場合は DirectWrite のエラー。成功時は S_OK。
/// </returns>
HRESULT DrawTateChuYoko(IDWriteTextLayout* text, const std::vector<TateChuYokoPlacement>& placements,
                        float right, float top, float pitch, UINT32 first, UINT32 last,
                        ID2D1RenderTarget* target, ID2D1SolidColorBrush* brush)
{
    D2D1::Matrix3x2F saved;
    target->GetTransform(&saved);
    for (const TateChuYokoPlacement& placement : placements) {
        if (placement.line < first || placement.line >= last) continue;
        float hitX, hitY;
        DWRITE_HIT_TEST_METRICS hit = {};
        const HRESULT status = text->HitTestTextPosition(placement.position, FALSE, &hitX, &hitY, &hit);
        if (FAILED(status)) return status;
        const D2D1::Matrix3x2F transform(placement.scaleX, 0.0f, 0.0f, 1.0f,
            right - placement.line * pitch + placement.x, top + hit.top + placement.y);
        target->SetTransform(transform * saved);
        target->DrawTextLayout(D2D1::Point2F(), placement.digits.Get(), brush,
            D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
        target->SetTransform(saved);
    }
    return S_OK;
}

/// <summary>
/// プレーンテキストの指定された範囲を既存の固定行高で描く。
/// </summary>
/// <param name="document">改ページ済みのプレーンテキスト文書。</param>
/// <param name="engine">文書のフォントとページ寸法で初期化済みの TextLayout。</param>
/// <param name="begin">ページに含まれる最初の表示行。</param>
/// <param name="stop">ページ終了後の最初の表示行、または文書の終端。</param>
/// <param name="target">描画先。</param>
/// <param name="brush">文字色のブラシ。</param>
/// <returns>
/// 成功時は S_OK、組版に失敗した場合は対応する HRESULT。
/// </returns>
HRESULT DrawPlainBody(const Document& document, const TextLayout& engine, Cursor begin, Cursor stop,
                      ID2D1RenderTarget* target, ID2D1SolidColorBrush* brush)
{
    const std::wstring& text = PlainText(document);
    const bool vertical = engine.Vertical();
    const float pitch = engine.Pitch();
    const float left = static_cast<float>(document.settings.left);
    const float right = static_cast<float>(document.settings.width - document.settings.right);
    const float top = engine.BodyTop();
    const D2D1_DRAW_TEXT_OPTIONS options = D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT;
    UINT32 paragraph = begin.paragraph;
    UINT32 rows = 0;
    while (paragraph < stop.paragraph || (paragraph == stop.paragraph && stop.line != 0)) {
        const UINT32 end = ParagraphEnd(text, paragraph);
        const UINT32 firstLine = paragraph == begin.paragraph ? begin.line : 0;
        if (paragraph < end) {
            PlainParagraph layout = {};
            HRESULT status = engine.Paragraph(document, paragraph, end - paragraph, layout);
            if (FAILED(status)) return status;
            const UINT32 lastLine = paragraph == stop.paragraph ? stop.line : layout.lineCount;
            // 段落全体の組版は保ったまま、対象の行・列が本文の先頭に来るよう描画原点をずらす。
            const float offset = (static_cast<float>(rows) - firstLine) * pitch;
            const float x = vertical ? right - engine.RubyCross() - pitch - offset : left;
            const float y = vertical ? top : top + engine.RubyCross() + offset;
            target->DrawTextLayout(D2D1::Point2F(x, y), layout.text.Get(), brush, options);
            if (!layout.tateChuYoko.empty()) {
                status = DrawTateChuYoko(layout.text.Get(), layout.tateChuYoko, x + pitch, y, pitch,
                    firstLine, lastLine, target, brush);
                if (FAILED(status)) return status;
            }
            for (const RubyPlacement& placement : layout.ruby) {
                if (placement.line < firstLine || placement.line >= lastLine) continue;
                float hitX, hitY;
                DWRITE_HIT_TEST_METRICS hit = {};
                status = layout.text->HitTestTextPosition(placement.position, FALSE, &hitX, &hitY, &hit);
                if (FAILED(status)) return status;
                const float baseOffset = (placement.advance - placement.base.advance) / 2;
                const float rubyOffset = (placement.advance - placement.reading.advance) / 2;
                const float line = placement.line * pitch;
                if (vertical) {
                    const float column = x - line;
                    const float start = y + hit.top;
                    target->DrawTextLayout(D2D1::Point2F(column, start + baseOffset),
                        placement.base.layout.Get(), brush, options);
                    if (!placement.base.tateChuYoko.empty()) {
                        status = DrawTateChuYoko(placement.base.layout.Get(), placement.base.tateChuYoko,
                            column + pitch, start + baseOffset, pitch, 0, 1, target, brush);
                        if (FAILED(status)) return status;
                    }
                    target->DrawTextLayout(D2D1::Point2F(column + pitch, start + rubyOffset),
                        placement.reading.layout.Get(), brush, options);
                } else {
                    const float row = y + line;
                    const float start = x + hit.left;
                    target->DrawTextLayout(D2D1::Point2F(start + baseOffset, row),
                        placement.base.layout.Get(), brush, options);
                    target->DrawTextLayout(D2D1::Point2F(start + rubyOffset, row + engine.BodyFrameTop() - placement.reading.size - placement.reading.frameTop),
                        placement.reading.layout.Get(), brush, options);
                }
            }
            rows += lastLine - firstLine;
        } else {
            ++rows;
        }
        if (paragraph == stop.paragraph) break;
        paragraph = NextParagraph(text, end);
    }
    return S_OK;
}

/// <summary>
/// 改ページに使ったものと同じ寸法で、指定された1ページを描画する。
/// </summary>
/// <param name="document">改ページ済みの文書。</param>
/// <param name="page">0 始まりのページ番号。</param>
/// <param name="target">ページを描画する Direct2D の描画先。</param>
/// <returns>
/// Direct2D または DirectWrite の処理結果を表す HRESULT。
/// </returns>
HRESULT DrawPage(const Document& document, size_t page, ID2D1RenderTarget* target)
{
    const Settings& s = document.settings;
    TextLayout layoutEngine;
    HRESULT status = layoutEngine.Initialize(document, document.font, NULL);
    if (SUCCEEDED(status)) status = layoutEngine.ApplyTextRendering(s, target);
    if (FAILED(status)) return status;
    ComPtr<ID2D1SolidColorBrush> brush;
    status = target->CreateSolidColorBrush(D2D1::ColorF(s.textColor), brush.GetAddressOf());
    if (FAILED(status)) return status;
    const float left = static_cast<float>(s.left);
    const float right = static_cast<float>(s.width - s.right);
    const float top = layoutEngine.BodyTop();
    ComPtr<IDWriteTextLayout> number;
    status = layoutEngine.PageNumber(document, page, number);
    if (FAILED(status)) return status;
    const Cursor begin = document.boundaries[page];
    const Cursor stop = document.boundaries[page + 1];

    target->BeginDraw();
    target->Clear(D2D1::ColorF(s.backgroundColor));
    // 本文の文字が余白やページ番号欄にはみ出さないようにする。
    const float clipLeft = layoutEngine.Vertical() ? right - layoutEngine.PlainCross() : left;
    const float clipHeight = document.markdown || layoutEngine.Vertical()
        ? layoutEngine.BodyHeight() : layoutEngine.PlainCross();
    target->PushAxisAlignedClip(D2D1::RectF(clipLeft, top, right, top + clipHeight), D2D1_ANTIALIAS_MODE_ALIASED);
    status = document.markdown
        ? DrawMarkdownBody(document, layoutEngine, begin, stop, target, brush.Get())
        : DrawPlainBody(document, layoutEngine, begin, stop, target, brush.Get());
    target->PopAxisAlignedClip();
    // 本文とは別のクリッピング領域を使ってページ番号を描く。
    if (SUCCEEDED(status) && number) {
        const float y = layoutEngine.NumberTop();
        target->PushAxisAlignedClip(D2D1::RectF(left, y, right, y + layoutEngine.NumberHeight()),
                                    D2D1_ANTIALIAS_MODE_ALIASED);
        target->DrawTextLayout(D2D1::Point2F(left, y), number.Get(), brush.Get(),
                               D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
        target->PopAxisAlignedClip();
    }
    const HRESULT drawStatus = target->EndDraw();
    return FAILED(status) ? status : drawStatus;
}

}

std::shared_ptr<const MarkdownBitmap> LoadMarkdownImage(const std::wstring& path, const Settings& settings,
                                                        size_t remaining)
{
    const HANDLE handle = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL,
                                      OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (handle == INVALID_HANDLE_VALUE) return std::shared_ptr<const MarkdownBitmap>();
    const std::unique_ptr<void, decltype(&CloseHandle)> file(handle, &CloseHandle);
    if (!IsImageFile(file.get())) return std::shared_ptr<const MarkdownBitmap>();

    ComScope com;
    if (!com.Ready()) return std::shared_ptr<const MarkdownBitmap>();
    ComPtr<IWICImagingFactory> factory;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(factory.GetAddressOf()))))
        return std::shared_ptr<const MarkdownBitmap>();
    ComPtr<IWICBitmapDecoder> decoder;
    const HRESULT opened = factory->CreateDecoderFromFileHandle(reinterpret_cast<ULONG_PTR>(file.get()),
        &GUID_VendorMicrosoft, WICDecodeMetadataCacheOnDemand, decoder.GetAddressOf());
    if (FAILED(opened)) return std::shared_ptr<const MarkdownBitmap>();
    GUID format = {};
    if (FAILED(decoder->GetContainerFormat(&format)) ||
        !(format == GUID_ContainerFormatPng || format == GUID_ContainerFormatJpeg || format == GUID_ContainerFormatBmp ||
          format == GUID_ContainerFormatGif || format == GUID_ContainerFormatTiff || format == GUID_ContainerFormatIco))
        return std::shared_ptr<const MarkdownBitmap>();

    ComPtr<IWICBitmapFrameDecode> frame;
    UINT width = 0, height = 0;
    if (FAILED(decoder->GetFrame(0, frame.GetAddressOf())) || FAILED(frame->GetSize(&width, &height)) ||
        !width || !height || static_cast<ULONGLONG>(width) * height > 100000000ULL)
        return std::shared_ptr<const MarkdownBitmap>();
    const double widthScale = (std::min)(4096, settings.width) / static_cast<double>(width);
    const double heightScale = (std::min)(4096, settings.height) / static_cast<double>(height);
    const double scale = (std::min)(1.0, (std::min)(widthScale, heightScale));
    const UINT scaledWidth = (std::max)(1U, static_cast<UINT>(width * scale));
    const UINT scaledHeight = (std::max)(1U, static_cast<UINT>(height * scale));
    const UINT stride = scaledWidth * 4, size = stride * scaledHeight;
    if (size > remaining) return std::shared_ptr<const MarkdownBitmap>();

    ComPtr<IWICFormatConverter> converter;
    if (FAILED(factory->CreateFormatConverter(converter.GetAddressOf())) ||
        FAILED(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone,
                                     NULL, 0.0, WICBitmapPaletteTypeCustom)))
        return std::shared_ptr<const MarkdownBitmap>();
    IWICBitmapSource* source = converter.Get();
    ComPtr<IWICBitmapScaler> scaler;
    if (scaledWidth != width || scaledHeight != height) {
        if (FAILED(factory->CreateBitmapScaler(scaler.GetAddressOf())) ||
            FAILED(scaler->Initialize(source, scaledWidth, scaledHeight, WICBitmapInterpolationModeFant)))
            return std::shared_ptr<const MarkdownBitmap>();
        source = scaler.Get();
    }
    const std::shared_ptr<MarkdownBitmap> bitmap = std::make_shared<MarkdownBitmap>();
    bitmap->width = scaledWidth;
    bitmap->height = scaledHeight;
    bitmap->pixels.resize(size);
    if (FAILED(source->CopyPixels(NULL, stride, size, bitmap->pixels.data()))) return std::shared_ptr<const MarkdownBitmap>();
    return bitmap;
}

Result Paginate(Document& document)
{
    PrepareRubyText(document);
    TextLayout layoutEngine;
    std::wstring font;
    HRESULT status = layoutEngine.Initialize(document, std::wstring(), &font);
    if (FAILED(status)) return LayoutResult(status);
    std::vector<Cursor> boundaries;
    const Cursor first = { 0, 0 };
    boundaries.push_back(first);
    if (document.markdown) {
        status = MarkdownBoundaries(document, layoutEngine, boundaries);
        if (FAILED(status)) return LayoutResult(status);
        document.font.swap(font);
        document.boundaries.swap(boundaries);
        return Success;
    }
    const UINT32 rowsPerPage = layoutEngine.RowsPerPage();
    const std::wstring& text = PlainText(document);
    UINT32 remaining = rowsPerPage;
    for (UINT32 start = 0; start < text.size();) {
        const UINT32 end = ParagraphEnd(text, start);
        UINT32 count = 1;
        if (start < end) {
            PlainParagraph layout = {};
            status = layoutEngine.Paragraph(document, start, end - start, layout);
            if (FAILED(status)) return LayoutResult(status);
            count = layout.lineCount;
        }
        UINT32 consumed = 0;
        // 次の表示行が新しいページを開始する場合にだけ、開始位置を記録する。
        while (consumed < count) {
            if (!remaining) {
                Cursor next = { start, consumed };
                boundaries.push_back(next);
                remaining = rowsPerPage;
            }
            const UINT32 append = (std::min)(remaining, count - consumed);
            consumed += append;
            remaining -= append;
        }
        start = NextParagraph(text, end);
    }
    // 各ページの開始位置と、そのページに含まれない終了位置を得るため、末尾に EOF を追加する。
    Cursor end = { static_cast<UINT32>(text.size()), 0 };
    boundaries.push_back(end);
    document.font.swap(font);
    document.boundaries.swap(boundaries);
    return Success;
}

DWORD BitmapSize(const Settings& settings)
{
    return kPixelOffset + BitmapStride(settings) * settings.height;
}

HRESULT RenderPageBitmap(const Document& document, size_t page, IWICImagingFactory* wic, IWICBitmap** output)
{
    if (document.boundaries.size() < 2 || page >= document.boundaries.size() - 1) return E_INVALIDARG;
    ComPtr<IWICBitmap> bitmap;
    const Settings& s = document.settings;
    const bool clearType = UsesClearType(s);
    // ClearType には不透明な描画面が必要。グレースケールでは乗算済みアルファの描画面も使える。
    const WICPixelFormatGUID& format = clearType ? GUID_WICPixelFormat32bppBGR : GUID_WICPixelFormat32bppPBGRA;
    HRESULT status = wic->CreateBitmap(s.width, s.height, format, WICBitmapCacheOnLoad, bitmap.GetAddressOf());
    if (FAILED(status)) return status;

    ComPtr<ID2D1Factory> factory;
    status = D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, factory.GetAddressOf());
    if (FAILED(status)) return status;
    ComPtr<ID2D1RenderTarget> target;
    const D2D1_RENDER_TARGET_PROPERTIES properties = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_SOFTWARE,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, clearType ? D2D1_ALPHA_MODE_IGNORE : D2D1_ALPHA_MODE_PREMULTIPLIED),
        96, 96);
    status = factory->CreateWicBitmapRenderTarget(bitmap.Get(), properties, target.GetAddressOf());
    if (SUCCEEDED(status)) status = DrawPage(document, page, target.Get());
    target.Reset();
    if (SUCCEEDED(status)) *output = bitmap.Detach();
    return status;
}

Result RenderPage(const Document& document, size_t page, BYTE* output)
{
    if (!output || document.boundaries.size() < 2 || page >= document.boundaries.size() - 1)
        return InvalidData;
    ComScope com;
    if (!com.Ready()) return LayoutResult(com.status);
    ComPtr<IWICImagingFactory> wic;
    HRESULT status = CoCreateInstance(CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER,
                                     IID_PPV_ARGS(wic.GetAddressOf()));
    if (FAILED(status)) return LayoutResult(status);
    ComPtr<IWICBitmap> bitmap;
    status = RenderPageBitmap(document, page, wic.Get(), bitmap.GetAddressOf());
    if (FAILED(status)) return LayoutResult(status);

    const Settings& s = document.settings;
    WriteHeaders(s, output);
    return LayoutResult(CopyPixels(bitmap.Get(), s, output + kPixelOffset));
}

}
