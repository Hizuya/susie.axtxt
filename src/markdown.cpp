#include "common.h"
#include "vendor/md4c/src/md4c.h"
extern "C" {
#include "vendor/md4c/src/entity.h"
}
#include <algorithm>
#include <map>
#include <new>

namespace axtxt {
namespace {

/// <summary>
/// 文字参照のコードポイントを UTF-16 に変換する。
/// </summary>
/// <param name="target">UTF-16 の出力先。</param>
/// <param name="value">Unicode のコードポイント。不正な値は U+FFFD に置き換える。</param>
void AppendCodePoint(std::wstring& target, unsigned value)
{
    if (value == 0 || value > 0x10ffff || (value >= 0xd800 && value <= 0xdfff)) value = 0xfffd;
    if (value <= 0xffff) {
        target.push_back(static_cast<wchar_t>(value));
    } else {
        value -= 0x10000;
        target.push_back(static_cast<wchar_t>(0xd800 + (value >> 10)));
        target.push_back(static_cast<wchar_t>(0xdc00 + (value & 0x3ff)));
    }
}

/// <summary>
/// MD4C が認識した数値文字参照と名前付き文字参照を展開する。
/// </summary>
/// <param name="target">表示文字列の出力先。</param>
/// <param name="text">MD4C から渡された文字参照。</param>
/// <param name="size">文字参照の UTF-16 コード単位数。</param>
void AppendEntity(std::wstring& target, const MD_CHAR* text, MD_SIZE size)
{
    if (text[1] == L'#') {
        const bool hex = text[2] == L'x' || text[2] == L'X';
        unsigned value = 0;
        for (MD_SIZE i = hex ? 3 : 2; i < size - 1; ++i) {
            const wchar_t c = text[i];
            const unsigned digit = c <= L'9' ? c - L'0' : (c | 0x20) - L'a' + 10;
            value = value * (hex ? 16 : 10) + digit;
        }
        AppendCodePoint(target, value);
        return;
    }

    // 名前付き文字参照は ASCII。未定義の名前は元の表示を保つ。
    std::string name;
    name.reserve(size);
    for (MD_SIZE i = 0; i < size; ++i)
        name.push_back(static_cast<char>(text[i]));
    const ENTITY* entity = entity_lookup(name.data(), name.size());
    if (!entity) {
        target.append(text, size);
        return;
    }
    AppendCodePoint(target, entity->codepoints[0]);
    if (entity->codepoints[1]) AppendCodePoint(target, entity->codepoints[1]);
}

/// <summary>
/// パーセントエスケープに使う16進数字の値。不正な場合は -1。
/// </summary>
int HexDigit(wchar_t value)
{
    if (value >= L'0' && value <= L'9') return value - L'0';
    value |= 0x20;
    return value >= L'a' && value <= L'f' ? value - L'a' + 10 : -1;
}

/// <summary>
/// 画像のリンク先を Windows の普通の相対パスに変換する。
/// </summary>
/// <param name="source">MD4C が解析した画像のリンク先。</param>
/// <returns>検査済みの相対パス。不正な場合は空文字列。</returns>
std::wstring ImageRelativePath(const MD_ATTRIBUTE& source)
{
    std::wstring value;
    for (size_t part = 0; source.size && source.substr_offsets[part] < source.size; ++part) {
        const MD_SIZE start = source.substr_offsets[part];
        const MD_SIZE length = source.substr_offsets[part + 1] - start;
        if (source.substr_types[part] == MD_TEXT_NULLCHAR) return std::wstring();
        if (source.substr_types[part] == MD_TEXT_ENTITY) AppendEntity(value, source.text + start, length);
        else value.append(source.text + start, length);
    }

    return ResourceRelativePath(value);
}

/// <summary>
/// Markdown のブロック、表示文字列、文字範囲を MD4C のコールバックから組み立てる。
/// </summary>
class MarkdownParser {
public:
    explicit MarkdownParser(Document& document)
        : document_(document), directory_(document.sourcePath.substr(0, document.sourcePath.find_last_of(L"\\/") + 1))
    {
    }

    /// <summary>
    /// 解析したブロックを文書に設定する。
    /// </summary>
    /// <returns>
    /// 成功時は Success、解析に失敗した場合は対応するエラー。
    /// </returns>
    Result Parse();

private:
    MarkdownParser& operator=(const MarkdownParser&) = delete;

    /// <summary>
    /// リストの次の番号と、まだ描画ブロックに付けていないマーカー。
    /// </summary>
    struct List {
        bool ordered;
        unsigned next;
        std::wstring marker;
        MarkdownTask task;
    };

    /// <summary>
    /// C のパーサーをまたいで例外が伝わらないよう、結果を保存して解析を中断する。
    /// </summary>
    /// <param name="data">MD4C に登録した MarkdownParser のアドレス。</param>
    /// <param name="callback">実行するイベント処理。</param>
    /// <returns>
    /// 継続する場合は 0、中断する場合は -1。
    /// </returns>
    template<class Callback>
    static int Run(void* data, Callback callback)
    {
        MarkdownParser& parser = *static_cast<MarkdownParser*>(data);
        try {
            callback(parser);
            return 0;
        } catch (const std::bad_alloc&) {
            parser.result_ = OutOfMemory;
        } catch (...) {
            parser.result_ = InternalError;
        }
        return -1;
    }

    /// <summary>
    /// 現在のリストと引用の深さを引き継いで描画ブロックを作る。
    /// </summary>
    /// <param name="type">新しく作る表示ブロックの種類。</param>
    /// <param name="heading">見出しの場合は 1～6、それ以外は 0。</param>
    void Start(MarkdownBlockType type, unsigned heading = 0)
    {
        MarkdownBlock block = {};
        block.type = type;
        block.heading = heading;
        block.listDepth = static_cast<unsigned>(lists_.size());
        if (block.listDepth > maxListDepth_) maxListDepth_ = block.listDepth;
        block.quoteDepth = quoteDepth_;
        block.admonitions = admonitions_;
        if (!lists_.empty()) {
            List& list = lists_.back();
            block.marker.swap(list.marker);
            block.task = list.task;
            list.task = MarkdownTask::None;
        }
        blocks_.push_back(std::move(block));
        active_ = true;
    }

    /// <summary>
    /// ブロック終端の改行を整理する。コードブロック中の空行は保持する。
    /// </summary>
    void Finish()
    {
        if (!active_) return;
        MarkdownBlock& block = blocks_.back();
        if (block.type == MarkdownBlockType::Code && !block.text.empty() && block.text.back() == L'\n')
            block.text.pop_back();
        active_ = false;
    }

    /// <summary>
    /// 内容より先に子コンテナが始まる項目や、空の項目のマーカーを確定する。
    /// </summary>
    void FinishMarker()
    {
        if (!lists_.empty() && (!lists_.back().marker.empty() || lists_.back().task != MarkdownTask::None)) {
            Start(MarkdownBlockType::Paragraph);
            Finish();
        }
    }

    /// <summary>
    /// ブロックの開始イベントを処理する。
    /// </summary>
    /// <param name="type">開始するブロックの種類。</param>
    /// <param name="detail">ブロックの種類に応じて MD4C が渡す付加情報。</param>
    void EnterBlock(MD_BLOCKTYPE type, const void* detail)
    {
        if (type == MD_BLOCK_TH || type == MD_BLOCK_TD) {
            MarkdownBlock& row = blocks_.back();
            MarkdownCell cell = {};
            const MD_ALIGN alignment = static_cast<const MD_BLOCK_TD_DETAIL*>(detail)->align;
            cell.alignment = alignment == MD_ALIGN_CENTER ? DWRITE_TEXT_ALIGNMENT_CENTER :
                             alignment == MD_ALIGN_RIGHT ? DWRITE_TEXT_ALIGNMENT_TRAILING :
                             DWRITE_TEXT_ALIGNMENT_LEADING;
            row.cells.push_back(std::move(cell));
            row.tableHeader = type == MD_BLOCK_TH;
            return;
        }
        Finish();
        switch (type) {
        case MD_BLOCK_QUOTE:
            FinishMarker();
            maxQuoteDepth_ = (std::max)(maxQuoteDepth_, ++quoteDepth_);
            break;
        case MD_BLOCK_ADMONITION: {
            FinishMarker();
            maxQuoteDepth_ = (std::max)(maxQuoteDepth_, ++quoteDepth_);
            const MarkdownAdmonition alert = { ++nextAdmonition_, quoteDepth_ };
            admonitions_.push_back(alert);
            const MD_ATTRIBUTE& label = static_cast<const MD_BLOCK_ADMONITION_DETAIL*>(detail)->type;
            Start(MarkdownBlockType::Paragraph);
            style_ = MarkdownBold;
            Text(MD_TEXT_NORMAL, label.text, label.size);
            blocks_.back().text.front() -= L'a' - L'A';
            style_ = 0;
            Finish();
            break;
        }
        case MD_BLOCK_OL:
        case MD_BLOCK_UL: {
            FinishMarker();
            const bool ordered = type == MD_BLOCK_OL;
            List list = { ordered, ordered ? static_cast<const MD_BLOCK_OL_DETAIL*>(detail)->start : 0,
                          std::wstring(), MarkdownTask::None };
            lists_.push_back(std::move(list));
            break;
        }
        case MD_BLOCK_LI: {
            List& list = lists_.back();
            const MD_BLOCK_LI_DETAIL& item = *static_cast<const MD_BLOCK_LI_DETAIL*>(detail);
            list.marker = list.ordered ? std::to_wstring(list.next++) + L"." : std::wstring();
            if (item.is_task) {
                list.task = item.task_mark == L' ' ? MarkdownTask::Unchecked : MarkdownTask::Checked;
            } else if (!list.ordered) {
                list.marker = L"\x2022";
            }
            break;
        }
        case MD_BLOCK_TR:
            Start(MarkdownBlockType::TableRow);
            break;
        case MD_BLOCK_FOOTNOTE_DEF_SECTION:
            Start(MarkdownBlockType::Heading, 3);
            blocks_.back().text = L"\u811a\u6ce8";
            Finish();
            break;
        case MD_BLOCK_FOOTNOTE_DEF: {
            const unsigned id = static_cast<const MD_BLOCK_FOOTNOTE_DEF_DETAIL*>(detail)->id;
            List note = { false, 0, std::to_wstring(id) + L".", MarkdownTask::None };
            lists_.push_back(std::move(note));
            break;
        }
        case MD_BLOCK_H:
            Start(MarkdownBlockType::Heading, static_cast<const MD_BLOCK_H_DETAIL*>(detail)->level);
            break;
        case MD_BLOCK_P:
            Start(MarkdownBlockType::Paragraph);
            break;
        case MD_BLOCK_CODE:
            Start(MarkdownBlockType::Code);
            break;
        case MD_BLOCK_HR:
            Start(MarkdownBlockType::Rule);
            break;
        case MD_BLOCK_BLANK: {
            MarkdownBlock block = {};
            block.type = MarkdownBlockType::Blank;
            block.blankLines = static_cast<const MD_BLOCK_BLANK_DETAIL*>(detail)->line_count;
            block.quoteDepth = quoteDepth_;
            block.admonitions = admonitions_;
            blocks_.push_back(std::move(block));
            break;
        }
        default:
            break;
        }
    }

    /// <summary>
    /// ブロックの終了イベントを処理する。
    /// </summary>
    /// <param name="type">終了するブロックの種類。</param>
    void LeaveBlock(MD_BLOCKTYPE type)
    {
        if (type == MD_BLOCK_TH || type == MD_BLOCK_TD) return;
        Finish();
        switch (type) {
        case MD_BLOCK_QUOTE: --quoteDepth_; break;
        case MD_BLOCK_ADMONITION:
            admonitions_.pop_back();
            --quoteDepth_;
            break;
        case MD_BLOCK_FOOTNOTE_DEF:
            FinishMarker();
            lists_.pop_back();
            break;
        case MD_BLOCK_LI: FinishMarker(); break;
        case MD_BLOCK_OL:
        case MD_BLOCK_UL: lists_.pop_back(); break;
        default: break;
        }
    }

    /// <summary>
    /// 画像を読み込み、同じパスを参照する箇所で画素データを共有する。
    /// </summary>
    /// <param name="source">MD4C が解析した画像のリンク先。</param>
    /// <returns>読み込んだ画像。失敗時は空。</returns>
    std::shared_ptr<const MarkdownBitmap> Image(const MD_ATTRIBUTE& source)
    {
        if (directory_.empty()) return std::shared_ptr<const MarkdownBitmap>();
        const std::wstring relative = ImageRelativePath(source);
        if (relative.empty()) return std::shared_ptr<const MarkdownBitmap>();
        const std::wstring path = FullPath(directory_ + relative);
        if (path.empty()) return std::shared_ptr<const MarkdownBitmap>();
        const auto found = images_.find(path);
        if (found != images_.end()) return found->second;
        std::shared_ptr<const MarkdownBitmap> bitmap = LoadMarkdownImage(path, document_.settings, imageBytesLeft_);
        if (bitmap) imageBytesLeft_ -= bitmap->pixels.size();
        images_.emplace(path, bitmap);
        return bitmap;
    }

    /// <summary>
    /// 現在の本文かセルを返す。タイトなリストの最初の文字では段落を作る。
    /// </summary>
    MarkdownText& CurrentText()
    {
        if (!active_) Start(MarkdownBlockType::Paragraph);
        MarkdownBlock& current = blocks_.back();
        return current.cells.empty() ? static_cast<MarkdownText&>(current) : current.cells.back();
    }

    /// <summary>
    /// 入れ子のインライン書式を重ね、読み込めた画像を本文に挿入する。
    /// </summary>
    /// <param name="type">開始するインライン書式の種類。</param>
    /// <param name="detail">インライン要素ごとの付加情報。</param>
    void EnterSpan(MD_SPANTYPE type, const void* detail)
    {
        if (suppressedSpans_) {
            ++suppressedSpans_;
            return;
        }
        styles_.push_back(style_);
        switch (type) {
        case MD_SPAN_STRONG: style_ |= MarkdownBold; break;
        case MD_SPAN_EM: style_ |= MarkdownItalic; break;
        case MD_SPAN_CODE: style_ |= MarkdownMonospace; break;
        case MD_SPAN_A: style_ |= MarkdownLink; break;
        case MD_SPAN_DEL: style_ |= MarkdownStrikethrough; break;
        case MD_SPAN_IMG: {
            if (imageDepth_++ != 0) break;
            const std::shared_ptr<const MarkdownBitmap> bitmap = Image(static_cast<const MD_SPAN_IMG_DETAIL*>(detail)->src);
            if (bitmap) {
                MarkdownText& content = CurrentText();
                const MarkdownImage image = { static_cast<UINT32>(content.text.size()), bitmap };
                content.images.push_back(image);
                content.text.push_back(L'\ufffc');
                suppressedSpans_ = 1;
            }
            break;
        }
        case MD_SPAN_FOOTNOTE_REF: {
            const unsigned id = static_cast<const MD_SPAN_FOOTNOTE_REF_DETAIL*>(detail)->id;
            const wchar_t digits[] = L"\u2070\u00b9\u00b2\u00b3\u2074\u2075\u2076\u2077\u2078\u2079";
            std::wstring number = std::to_wstring(id);
            for (size_t i = 0; i < number.size(); ++i) number[i] = digits[number[i] - L'0'];
            Text(MD_TEXT_NORMAL, number.data(), static_cast<MD_SIZE>(number.size()));
            break;
        }
        default: break;
        }
    }

    /// <summary>
    /// インライン書式を元に戻し、画像の代替テキストの処理を終える。
    /// </summary>
    /// <param name="type">終了するインライン要素。</param>
    void LeaveSpan(MD_SPANTYPE type)
    {
        if (suppressedSpans_ && --suppressedSpans_) return;
        if (type == MD_SPAN_IMG) --imageDepth_;
        style_ = styles_.back();
        styles_.pop_back();
    }

    /// <summary>
    /// 表示本文と、それに対応する UTF-16 の文字範囲を追加する。
    /// </summary>
    /// <param name="type">テキスト、改行、文字参照などの種類。</param>
    /// <param name="text">MD4C から渡された UTF-16 文字列。</param>
    /// <param name="size">文字列の UTF-16 コード単位数。</param>
    void Text(MD_TEXTTYPE type, const MD_CHAR* text, MD_SIZE size)
    {
        if (suppressedSpans_) return;
        MarkdownText& block = CurrentText();
        const UINT32 start = static_cast<UINT32>(block.text.size());
        switch (type) {
        case MD_TEXT_BR: block.text.push_back(L'\n'); break;
        case MD_TEXT_SOFTBR: block.text.push_back(L' '); break;
        case MD_TEXT_NULLCHAR: block.text.push_back(L'\xfffd'); break;
        case MD_TEXT_ENTITY: AppendEntity(block.text, text, size); break;
        default: block.text.append(text, size); break;
        }
        const UINT32 length = static_cast<UINT32>(block.text.size()) - start;
        if (style_ && length) {
            if (!block.spans.empty()) {
                MarkdownSpan& previous = block.spans.back();
                if (previous.style == style_ && previous.range.startPosition + previous.range.length == start) {
                    previous.range.length += length;
                    return;
                }
            }
            const MarkdownSpan span = { { start, length }, style_ };
            block.spans.push_back(span);
        }
    }

    Document& document_;
    const std::wstring directory_;
    std::map<std::wstring, std::shared_ptr<const MarkdownBitmap>> images_;
    // x86 ホストで一つの文書が保持する画像の画素データを制限する。
    size_t imageBytesLeft_ = kDocumentImageBytes;
    std::vector<MarkdownBlock> blocks_;
    std::vector<List> lists_;
    std::vector<unsigned> styles_;
    std::vector<MarkdownAdmonition> admonitions_;
    unsigned quoteDepth_ = 0;
    unsigned maxListDepth_ = 0;
    unsigned maxQuoteDepth_ = 0;
    unsigned nextAdmonition_ = 0;
    unsigned style_ = 0;
    unsigned imageDepth_ = 0;
    unsigned suppressedSpans_ = 0;
    bool active_ = false;
    Result result_ = Success;
};

Result MarkdownParser::Parse()
{
    MD_PARSER callbacks = {};
    callbacks.flags = MD_DIALECT_GITHUB | MD_FLAG_NOHTML | MD_FLAG_PRESERVEBLANKLINES;
    callbacks.enter_block = [](MD_BLOCKTYPE type, void* detail, void* data) {
        return Run(data, [=](MarkdownParser& parser) { parser.EnterBlock(type, detail); });
    };
    callbacks.leave_block = [](MD_BLOCKTYPE type, void*, void* data) {
        return Run(data, [=](MarkdownParser& parser) { parser.LeaveBlock(type); });
    };
    callbacks.enter_span = [](MD_SPANTYPE type, void* detail, void* data) {
        return Run(data, [=](MarkdownParser& parser) { parser.EnterSpan(type, detail); });
    };
    callbacks.leave_span = [](MD_SPANTYPE type, void*, void* data) {
        return Run(data, [=](MarkdownParser& parser) { parser.LeaveSpan(type); });
    };
    callbacks.text = [](MD_TEXTTYPE type, const MD_CHAR* text, MD_SIZE size, void* data) {
        return Run(data, [=](MarkdownParser& parser) { parser.Text(type, text, size); });
    };
    if (md_parse(document_.text.c_str(), static_cast<MD_SIZE>(document_.text.size()), &callbacks, this) != 0)
        return result_ == Success ? OutOfMemory : result_;
    document_.markdownBlocks.swap(blocks_);
    document_.markdownListDepth = maxListDepth_;
    document_.markdownQuoteDepth = maxQuoteDepth_;
    document_.markdown = true;
    return Success;
}

}

std::wstring ResourceRelativePath(const std::wstring& value)
{
    std::wstring path;
    for (size_t offset = 0; offset < value.size();) {
        if (value[offset] != L'%') {
            path.push_back(value[offset++]);
            continue;
        }
        std::string bytes;
        do {
            if (offset + 2 >= value.size()) return std::wstring();
            const int high = HexDigit(value[offset + 1]), low = HexDigit(value[offset + 2]);
            if (high < 0 || low < 0) return std::wstring();
            const char byte = static_cast<char>(high * 16 + low);
            if (byte == '/' || byte == '\\') return std::wstring();
            bytes.push_back(byte);
            offset += 3;
        } while (offset < value.size() && value[offset] == L'%');
        const int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes.data(),
                                              static_cast<int>(bytes.size()), NULL, 0);
        if (!count) return std::wstring();
        const size_t start = path.size();
        path.resize(start + count);
        if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes.data(),
                                static_cast<int>(bytes.size()), &path[start], count)) return std::wstring();
    }

    std::replace(path.begin(), path.end(), L'/', L'\\');
    if (path.empty() || path.front() == L'\\' || path.back() == L'\\' ||
        path.find_first_of(L":<>\"|?*") != std::wstring::npos) return std::wstring();
    for (size_t i = 0; i < path.size(); ++i)
        if (path[i] < L' ') return std::wstring();

    for (size_t start = 0; start < path.size();) {
        const size_t end = path.find(L'\\', start);
        const std::wstring part = path.substr(start, end - start);
        if (!part.empty() && part != L"." && part != L"..") {
            if (part.back() == L' ' || part.back() == L'.') return std::wstring();
            std::wstring stem = part.substr(0, part.find(L'.'));
            while (!stem.empty() && stem.back() == L' ') stem.pop_back();
            if (Equal(stem, L"CON") || Equal(stem, L"PRN") || Equal(stem, L"AUX") || Equal(stem, L"NUL") ||
                Equal(stem, L"CONIN$") || Equal(stem, L"CONOUT$")) return std::wstring();
            if (stem.size() == 4 && (Equal(stem.substr(0, 3), L"COM") || Equal(stem.substr(0, 3), L"LPT")) &&
                wcschr(L"0123456789\u00b9\u00b2\u00b3", stem[3])) return std::wstring();
        }
        if (end == std::wstring::npos) break;
        start = end + 1;
    }
    return path;
}

Result ParseMarkdown(Document& document)
{
    MarkdownParser parser(document);
    return parser.Parse();
}

}
