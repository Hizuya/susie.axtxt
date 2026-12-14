#include "common.h"
#include <algorithm>
#include <cwchar>

namespace axtxt {
namespace {

/// <summary>
/// char の既定の符号に依存せず、1バイトを符号なしで読み取る。
/// </summary>
/// <param name="bytes">読み取り元のバイト列。</param>
/// <param name="offset">範囲内のバイト位置。</param>
/// <returns>
/// 指定位置の符号なしバイト値。
/// </returns>
unsigned int ByteAt(const std::vector<char>& bytes, size_t offset)
{
    return static_cast<unsigned char>(bytes[offset]);
}

/// <summary>
/// 指定した Windows コードページで必要な UTF-16 の長さを求め、変換結果を格納する。
/// </summary>
/// <param name="bytes">変換元のバイト列。</param>
/// <param name="start">変換を始めるバイト位置。</param>
/// <param name="codePage">Windows のコードページ番号。</param>
/// <param name="flags">MultiByteToWideChar に渡す変換フラグ。</param>
/// <param name="text">変換後の UTF-16 文字列の格納先。</param>
/// <returns>
/// 変換に成功した場合は true。変換対象が空の場合も true。
/// </returns>
bool DecodeMultiByte(const std::vector<char>& bytes, size_t start, UINT codePage, DWORD flags,
                     std::wstring& text)
{
    text.clear();
    if (start == bytes.size()) return true;
    const int length = static_cast<int>(bytes.size() - start);
    const char* source = &bytes[start];
    const int count = MultiByteToWideChar(codePage, flags, source, length, NULL, 0);
    if (!count) return false;
    text.resize(count);
    return MultiByteToWideChar(codePage, flags, source, length, &text[0], count) == count;
}

/// <summary>
/// 未対応の制御文字、U+FFFE・U+FFFF、不正な UTF-16 サロゲートペアを拒否する。
/// </summary>
/// <param name="text">検証する UTF-16 文字列。</param>
/// <returns>
/// プレーンテキストとして扱える場合は true。
/// </returns>
bool IsText(const std::wstring& text)
{
    for (size_t i = 0; i < text.size(); ++i) {
        const wchar_t c = text[i];
        if ((c < 0x20 && c != L'\t' && c != L'\r' && c != L'\n' && c != L'\f') ||
            (c >= 0x7f && c <= 0x9f) || c == 0xfffe || c == 0xffff) return false;
        // サロゲートペアの両方を検証してから下位サロゲートの分も進める。
        if (c >= 0xd800 && c <= 0xdbff) {
            if (++i >= text.size() || text[i] < 0xdc00 || text[i] > 0xdfff) return false;
        } else if (c >= 0xdc00 && c <= 0xdfff) {
            return false;
        }
    }
    return true;
}

/// <summary>
/// 検出したバイト順に従って Windows の UTF-16 コード単位を組み立てる。
/// </summary>
/// <param name="bytes">変換元のバイト列。</param>
/// <param name="start">BOM を除く本文の先頭位置。</param>
/// <param name="encoding">入力のバイト順。Utf16Le または Utf16Be を指定する。</param>
/// <param name="text">変換後の文字列の格納先。</param>
/// <returns>
/// 残りのバイト数が偶数で変換できた場合は true。
/// </returns>
bool DecodeUtf16(const std::vector<char>& bytes, size_t start, Encoding encoding, std::wstring& text)
{
    const size_t size = bytes.size() - start;
    if (size % 2) return false;
    text.resize(size / 2);
    const size_t high = encoding == Utf16Le ? 1 : 0;
    for (size_t i = 0; i < size; i += 2) {
        text[i / 2] = static_cast<wchar_t>((ByteAt(bytes, start + i + high) << 8) |
                                         ByteAt(bytes, start + i + 1 - high));
    }
    return true;
}

/// <summary>
/// 統計的な判定より先に、先頭の BOM を調べる。
/// </summary>
/// <param name="bytes">BOM を検査するバイト列。</param>
/// <param name="start">BOM を除く本文の先頭位置の格納先。</param>
/// <returns>
/// BOM が示す文字コード。BOM がなければ Auto、UTF-32 の BOM なら InvalidEncoding。
/// </returns>
Encoding ReadBom(const std::vector<char>& bytes, size_t& start)
{
    start = 0;
    // リトルエンディアンでは先頭が共通なので、UTF-16LE より先に UTF-32 の BOM を調べる。
    if (bytes.size() >= 4 &&
        ((ByteAt(bytes, 0) == 0xff && ByteAt(bytes, 1) == 0xfe &&
          ByteAt(bytes, 2) == 0 && ByteAt(bytes, 3) == 0) ||
         (ByteAt(bytes, 0) == 0 && ByteAt(bytes, 1) == 0 &&
          ByteAt(bytes, 2) == 0xfe && ByteAt(bytes, 3) == 0xff))) return InvalidEncoding;
    if (bytes.size() >= 3 && ByteAt(bytes, 0) == 0xef &&
        ByteAt(bytes, 1) == 0xbb && ByteAt(bytes, 2) == 0xbf) {
        start = 3;
        return Utf8;
    }
    if (bytes.size() >= 2) {
        if (ByteAt(bytes, 0) == 0xff && ByteAt(bytes, 1) == 0xfe) {
            start = 2;
            return Utf16Le;
        }
        if (ByteAt(bytes, 0) == 0xfe && ByteAt(bytes, 1) == 0xff) {
            start = 2;
            return Utf16Be;
        }
    }
    return Auto;
}

/// <summary>
/// EUC-JP の2バイト文字と3バイト文字で共通のバイト範囲かを確認する。
/// </summary>
/// <param name="c">検証する符号なしバイト値。</param>
/// <returns>
/// 0xA1 から 0xFE の範囲内なら true。
/// </returns>
bool EucTrail(unsigned int c) { return c >= 0xa1 && c <= 0xfe; }

/// <summary>
/// EUC-JP を検証し、補助漢字を Windows の CP20932 が扱う形式にしてデコードする。
/// </summary>
/// <param name="bytes">変換する EUC-JP のバイト列。</param>
/// <param name="start">本文の開始バイト位置。</param>
/// <param name="text">変換結果の格納先。</param>
/// <returns>
/// バイト列が有効で、UTF-16 に変換できた場合は true。
/// </returns>
bool DecodeEucJp(const std::vector<char>& bytes, size_t start, std::wstring& text)
{
    size_t firstSs3 = bytes.size();
    for (size_t i = start; i < bytes.size(); ++i) {
        const unsigned int c = ByteAt(bytes, i);
        if (c < 0x80) continue;
        if (++i == bytes.size()) return false;
        const unsigned int next = ByteAt(bytes, i);
        // SS2 は半角カナ、SS3 は2バイトの JIS X 0212 コードを導入する。
        if (c == 0x8e) {
            if (next < 0xa1 || next > 0xdf) return false;
        } else if (c == 0x8f) {
            if (firstSs3 == bytes.size()) firstSs3 = i - 1;
            if (!EucTrail(next) || ++i == bytes.size() || !EucTrail(ByteAt(bytes, i))) return false;
        } else if (!EucTrail(c) || !EucTrail(next)) {
            return false;
        }
    }
    if (firstSs3 == bytes.size()) return DecodeMultiByte(bytes, start, 20932, MB_ERR_INVALID_CHARS, text);

    // CP20932 は SS3 に続く2バイトを、末尾の上位ビットを落とした形で受け取る。
    std::vector<char> packed;
    packed.reserve(bytes.size() - start - 1);
    packed.insert(packed.end(), bytes.begin() + start, bytes.begin() + firstSs3);
    for (size_t i = firstSs3; i < bytes.size(); ++i) {
        if (ByteAt(bytes, i) == 0x8f) {
            packed.push_back(bytes[++i]);
            packed.push_back(static_cast<char>(ByteAt(bytes, ++i) & 0x7f));
        } else {
            packed.push_back(bytes[i]);
        }
    }
    return DecodeMultiByte(packed, 0, 20932, MB_ERR_INVALID_CHARS, text);
}

/// <summary>
/// CP51932 の JIS 行・点および半角カナを CP932 のバイト位置に変換してデコードする。
/// </summary>
/// <param name="bytes">CP51932 のバイト列。</param>
/// <param name="start">本文の開始バイト位置。</param>
/// <param name="text">変換結果の格納先。</param>
/// <returns>
/// CP51932 のバイト列が有効で、UTF-16 に変換できた場合は true。
/// </returns>
bool DecodeCp51932(const std::vector<char>& bytes, size_t start, std::wstring& text)
{
    std::vector<char> cp932;
    cp932.reserve(bytes.size() - start);
    for (size_t i = start; i < bytes.size(); ++i) {
        const unsigned int lead = ByteAt(bytes, i);
        if (lead < 0x80) {
            cp932.push_back(bytes[i]);
            continue;
        }
        if (++i == bytes.size()) return false;
        const unsigned int trail = ByteAt(bytes, i);
        if (lead == 0x8e) {
            if (trail < 0xa1 || trail > 0xdf) return false;
            cp932.push_back(bytes[i]);
            continue;
        }
        // CP51932 で扱う2バイト域。JIS X 0212 の3バイト形式は範囲外になる。
        if (!EucTrail(lead) || !EucTrail(trail)) return false;
        const unsigned int row = lead - 0x80;
        const unsigned int cell = trail - 0x80;
        const unsigned int shiftLead = (row - 0x21) / 2 + (row <= 0x5e ? 0x81 : 0xc1);
        const unsigned int shiftTrail = (row & 1)
            ? cell + (cell < 0x60 ? 0x1f : 0x20)
            : cell + 0x7e;
        cp932.push_back(static_cast<char>(shiftLead));
        cp932.push_back(static_cast<char>(shiftTrail));
    }
    return DecodeMultiByte(cp932, 0, 932, MB_ERR_INVALID_CHARS, text);
}

// 自動判定で ISO-2022-JP を採用するには、対応する文字集合の指示またはシフトが必要となる。
/// <summary>
/// JIS の文字集合とカナのシフトを追跡し、対応する ISO-2022-JP の種類を判定する。
/// </summary>
/// <param name="bytes">検証するバイト列。</param>
/// <param name="variant">検出した ISO-2022-JP の系統の格納先。</param>
/// <returns>
/// 対応する指定またはシフトがあり、バイト列が有効なら true。
/// </returns>
bool ScanIso2022(const std::vector<char>& bytes, Encoding& variant)
{
    enum Mode { SingleByte, DoubleByte, Kana };
    Mode mode = SingleByte;
    bool shifted = false, designated = false;
    variant = Iso2022Jp;
    for (size_t i = 0; i < bytes.size(); ++i) {
        const unsigned int c = ByteAt(bytes, i);
        if (c == 0x1b) {
            if (shifted || bytes.size() - i < 3) return false;
            const unsigned int first = ByteAt(bytes, ++i);
            const unsigned int second = ByteAt(bytes, ++i);
            if (first == '(' && (second == 'B' || second == 'J')) {
                mode = SingleByte;
                designated = true;
            } else if (first == '$' && (second == '@' || second == 'B')) {
                mode = DoubleByte;
                designated = true;
            } else if (first == '(' && second == 'I') {
                mode = Kana;
                designated = true;
                if (variant != Iso2022JpShiftKana) variant = Iso2022JpKana;
            } else if (first != '&' || second != '@' || bytes.size() - i < 4 ||
                       ByteAt(bytes, i + 1) != 0x1b || ByteAt(bytes, i + 2) != '$' ||
                       ByteAt(bytes, i + 3) != 'B') {
                return false;
            }
            continue;
        }
        // SO と SI は、文字集合の指定を保ったまま1バイトのカナに切り替え、元に戻す。
        if (c == 0x0e || c == 0x0f) {
            if (shifted == (c == 0x0e)) return false;
            shifted = c == 0x0e;
            designated = true;
            variant = Iso2022JpShiftKana;
            continue;
        }
        if (c == '\r' || c == '\n' || c == '\t' || c == '\f') continue;
        if (c < 0x20 || c >= 0x7f) return false;
        if (shifted || mode == Kana) {
            if (c < 0x21 || c > 0x5f) return false;
        } else if (mode == DoubleByte) {
            if (c < 0x21 || ++i == bytes.size() ||
                ByteAt(bytes, i) < 0x21 || ByteAt(bytes, i) > 0x7e) return false;
        }
    }
    return designated && !shifted;
}

/// <summary>
/// Windows に渡す前に、SO と SI を明示的なエスケープシーケンスに変換する。
/// </summary>
/// <param name="bytes">検証済みの CP50222 のバイト列。</param>
/// <param name="expanded">変換後のバイト列の追加先。</param>
void ExpandIsoKanaShift(const std::vector<char>& bytes, std::vector<char>& expanded)
{
    char designation = '(';
    char charset = 'B';
    expanded.reserve(bytes.size());
    for (size_t i = 0; i < bytes.size(); ++i) {
        const char c = bytes[i];
        if (c == '\x0e' || c == '\x0f') {
            // Windows の 50222 デコーダーが、シフト中のカナを JIS の2バイト文字として読む場合がある。
            // 同じ切り替えを 50221 の明示的なカナ指定で表す。
            expanded.push_back('\x1b');
            expanded.push_back(c == '\x0e' ? '(' : designation);
            expanded.push_back(c == '\x0e' ? 'I' : charset);
        } else {
            expanded.push_back(c);
            if (c == '\x1b') {
                const char first = bytes[++i];
                const char second = bytes[++i];
                expanded.push_back(first);
                expanded.push_back(second);
                if (first != '&') {
                    designation = first;
                    charset = second;
                }
            }
        }
    }
}

/// <summary>
/// 1つの文字コードで変換し、結果がプレーンテキストとして扱えることを検証する。
/// </summary>
/// <param name="bytes">変換元のバイト列。</param>
/// <param name="start">本文の先頭バイト位置。</param>
/// <param name="encoding">使用する具体的な文字コード。</param>
/// <param name="text">変換結果の格納先。</param>
/// <returns>
/// 変換でき、結果がプレーンテキストとして有効なら true。
/// </returns>
bool DecodeAs(const std::vector<char>& bytes, size_t start, Encoding encoding, std::wstring& text)
{
    bool valid = false;
    switch (encoding) {
    case Utf8:
        valid = DecodeMultiByte(bytes, start, CP_UTF8, MB_ERR_INVALID_CHARS, text);
        break;
    case Utf16Le:
    case Utf16Be:
        valid = DecodeUtf16(bytes, start, encoding, text);
        break;
    case Cp932:
        valid = DecodeMultiByte(bytes, start, 932, MB_ERR_INVALID_CHARS, text);
        break;
    case EucJp:
        valid = DecodeEucJp(bytes, start, text);
        break;
    case Cp51932:
        valid = DecodeCp51932(bytes, start, text);
        break;
    case Iso2022Jp:
    case Iso2022JpKana:
    case Iso2022JpShiftKana: {
        Encoding variant;
        const bool usesEscapes = std::find(bytes.begin(), bytes.end(), '\x1b') != bytes.end() ||
                                 std::find(bytes.begin(), bytes.end(), '\x0e') != bytes.end() ||
                                 std::find(bytes.begin(), bytes.end(), '\x0f') != bytes.end();
        if (usesEscapes && (!ScanIso2022(bytes, variant) || variant > encoding)) return false;
        for (size_t i = 0; i < bytes.size(); ++i) {
            if (ByteAt(bytes, i) >= 0x80) return false;
        }
        // Windows が一部の SO/SI 区間を誤変換するため、明示的なカナ指定に置き換える。
        if (encoding == Iso2022JpShiftKana && usesEscapes) {
            std::vector<char> expanded;
            ExpandIsoKanaShift(bytes, expanded);
            valid = DecodeMultiByte(expanded, 0, 50221, 0, text);
        } else {
            const UINT cp = encoding == Iso2022Jp ? 50220 : 50221;
            valid = DecodeMultiByte(bytes, start, cp, 0, text);
        }
        valid = valid && text.find(L'\ufffd') == std::wstring::npos;
        break;
    }
    default:
        break;
    }
    return valid && IsText(text);
}

/// <summary>
/// 文字コード判定の手掛かりにする全角のかな文字かを調べる。
/// </summary>
/// <param name="c">判定する UTF-16 コード単位。</param>
/// <returns>
/// 判定用のかなの範囲内なら true。
/// </returns>
bool IsKana(wchar_t c) { return c >= 0x3041 && c <= 0x30fe; }
/// <summary>
/// 日本語らしさの判定に使う BMP 内の漢字の範囲かを調べる。
/// </summary>
/// <param name="c">判定する UTF-16 コード単位。</param>
/// <returns>
/// 判定用の漢字の範囲内なら true。
/// </returns>
bool IsHan(wchar_t c) { return (c >= 0x3400 && c <= 0x9fff) || (c >= 0xf900 && c <= 0xfaff); }

/// <summary>
/// 変換できた候補について、バイトの配置と Unicode の文字範囲から確からしさを評価する。
/// </summary>
/// <param name="bytes">変換前のバイト列。</param>
/// <param name="encoding">評価する文字コード候補。</param>
/// <param name="text">候補の文字コードで変換した本文。</param>
/// <returns>
/// 候補の評価点。値が高いほど確からしい。
/// </returns>
int Score(const std::vector<char>& bytes, Encoding encoding, const std::wstring& text)
{
    int ascii = 0, kana = 0, han = 0, halfKana = 0, symbols = 0, other = 0, privateUse = 0;
    for (size_t i = 0; i < text.size(); ++i) {
        const wchar_t c = text[i];
        if (c < 0x80) ++ascii;
        else if (IsKana(c)) ++kana;
        else if (IsHan(c)) ++han;
        else if (c >= 0xff61 && c <= 0xff9f) ++halfKana;
        else if ((c >= 0x3000 && c <= 0x303f) || (c >= 0xff01 && c <= 0xff60)) ++symbols;
        else if (c >= 0xe000 && c <= 0xf8ff) ++privateUse;
        else ++other;
    }
    const int size = static_cast<int>(text.size());
    if (!size) return 0;
    const int nonAscii = size - ascii;
    const int japanese = kana + han + symbols;
    if (encoding == Utf8) {
        // 完全で正しい UTF-8 の並びは、文字の種類にかかわらず判定の手掛かりになる。
        return nonAscii >= 3 ? 94 : 86;
    }
    if (encoding == Utf16Le || encoding == Utf16Be) {
        // UTF-16 の ASCII 文字は、どちらの位置が上位バイトかを判定する手掛かりになる。
        int alignedZeros = 0, oppositeZeros = 0;
        const size_t high = encoding == Utf16Le ? 1 : 0;
        for (size_t i = 0; i < bytes.size(); i += 2) {
            if (bytes[i + high] == 0) ++alignedZeros;
            if (bytes[i + 1 - high] == 0) ++oppositeZeros;
        }
        if (alignedZeros && alignedZeros > oppositeZeros &&
            (kana + han + symbols + ascii) >= size / 2) return 103;
        if (size >= 2 && japanese == size && kana > 0)
            return 86 + (kana * 12 / size);
        if (size >= 2 && japanese * 10 >= size * 9 && kana >= 2)
            return 86 + (kana * 12 / size);
        if (size >= 2 && japanese == size && !oppositeZeros) return 68;
        return 20 + japanese * 32 / size;
    }
    if (!nonAscii) return 55;
    // 半角カタカナは CP932 で有効だが、EUC-JP を誤読したときにも連続して現れることがある。
    return 55 + (kana * 30 + han * 24 + symbols * 18 + halfKana * 12 -
                 other * 12 - privateUse * 25) / nonAscii;
}

/// <summary>
/// CRLF と CR をその場で LF にそろえ、レイアウト処理の段落区切りを統一する。
/// </summary>
/// <param name="text">改行をその場で置き換える UTF-16 文字列。</param>
void NormalizeNewlines(std::wstring& text)
{
    size_t write = 0;
    for (size_t read = 0; read < text.size(); ++read) {
        const wchar_t c = text[read];
        if (c == L'\r' && read + 1 < text.size() && text[read + 1] == L'\n') ++read;
        text[write++] = c == L'\r' ? L'\n' : c;
    }
    text.resize(write);
}

}

Encoding ParseEncoding(const std::wstring& name)
{
    if (Equal(name, L"Auto")) return Auto;
    const wchar_t* codePage = name.c_str();
    if (name.size() > 2 && CompareStringOrdinal(codePage, 2, L"CP", 2, TRUE) == CSTR_EQUAL)
        codePage += 2;
    if (Equal(name, L"UTF-8") || wcscmp(codePage, L"65001") == 0) return Utf8;
    if (Equal(name, L"UTF-16LE") || wcscmp(codePage, L"1200") == 0) return Utf16Le;
    if (Equal(name, L"UTF-16BE") || wcscmp(codePage, L"1201") == 0) return Utf16Be;
    if (wcscmp(codePage, L"932") == 0 || Equal(name, L"Shift-JIS") || Equal(name, L"Shift_JIS") ||
        Equal(name, L"Windows-31J")) return Cp932;
    if (Equal(name, L"EUC-JP") || wcscmp(codePage, L"20932") == 0) return EucJp;
    if (wcscmp(codePage, L"51932") == 0) return Cp51932;
    if (Equal(name, L"ISO-2022-JP") || wcscmp(codePage, L"50220") == 0) return Iso2022Jp;
    if (wcscmp(codePage, L"50221") == 0) return Iso2022JpKana;
    if (wcscmp(codePage, L"50222") == 0) return Iso2022JpShiftKana;
    return InvalidEncoding;
}

void DefaultEncodingPriority(std::vector<Encoding>& priority)
{
    const Encoding order[] = { Utf8, Cp932, EucJp, Iso2022Jp, Utf16Le, Utf16Be,
                               Iso2022JpKana, Iso2022JpShiftKana };
    priority.assign(order, order + _countof(order));
}

bool DecodeUtf8(const std::vector<char>& bytes, std::wstring& text)
{
    size_t start = 0;
    const Encoding bom = ReadBom(bytes, start);
    return (bom == Auto || bom == Utf8) && DecodeAs(bytes, start, Utf8, text);
}

bool DecodeText(const std::vector<char>& bytes, Encoding encoding,
                const std::vector<Encoding>& priority, std::wstring& text)
{
    size_t start = 0;
    const Encoding bom = ReadBom(bytes, start);
    if (bom == InvalidEncoding || (bom != Auto && encoding != Auto && encoding != bom)) return false;
    if (bom != Auto) encoding = bom;
    if (encoding == Auto) {
        Encoding iso;
        if (ScanIso2022(bytes, iso)) {
            encoding = iso;
        } else {
            bool ascii = true;
            for (size_t i = 0; i < bytes.size(); ++i) {
                const unsigned int c = ByteAt(bytes, i);
                if (c >= 0x7f || (c < 0x20 && c != '\r' && c != '\n' && c != '\t' && c != '\f')) {
                    ascii = false;
                    break;
                }
            }
            if (ascii) encoding = Utf8;
        }
    }
    if (encoding == Auto) {
        // 大きな文書の変換結果を候補数分保持せず、評価点だけを残す。
        const Encoding choices[] = { Utf8, Utf16Le, Utf16Be, Cp932, EucJp, Cp51932 };
        const bool tryCp51932 = std::find(priority.begin(), priority.end(), Cp51932) != priority.end();
        const int kNoMatch = -1000;
        int scores[InvalidEncoding];
        std::fill(scores, scores + _countof(scores), kNoMatch);
        int best = kNoMatch;
        for (size_t i = 0; i < _countof(choices); ++i) {
            // CP51932 は優先順で明示した場合にだけ自動判定の候補に加える。
            if (choices[i] == Cp51932 && !tryCp51932) continue;
            if (DecodeAs(bytes, start, choices[i], text)) {
                scores[choices[i]] = Score(bytes, choices[i], text);
                best = (std::max)(best, scores[choices[i]]);
            }
        }
        if (best == kNoMatch) return false;
        // 評価点が近い候補は、ユーザーが指定した優先順で決める。
        for (size_t i = 0; i < priority.size(); ++i) {
            if (scores[priority[i]] >= best - 5) {
                encoding = priority[i];
                break;
            }
        }
    }
    if (!DecodeAs(bytes, start, encoding, text)) return false;
    NormalizeNewlines(text);
    return true;
}

}
