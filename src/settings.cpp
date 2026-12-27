#include "common.h"
#include <objbase.h>
#include <pathcch.h>
#include <algorithm>
#include <cwchar>
#include <cfloat>
#include <climits>
#include <locale.h>
#include <map>
#include <utility>
#include <stdlib.h>

#pragma comment(lib, "pathcch.lib")

namespace axtxt {
namespace {

/// <summary>
/// Win32 のファイルハンドルをスコープ内で管理する。
/// </summary>
struct FileHandle {
    /// <summary>
    /// CreateFileW の結果を保持し、無効なハンドルもそのまま扱う。
    /// </summary>
    /// <param name="handle">所有権を引き受けるハンドル。INVALID_HANDLE_VALUE も渡せる。</param>
    explicit FileHandle(HANDLE handle) : value(handle) {}
    /// <summary>
    /// どの経路で戻っても、有効なハンドルは閉じる。
    /// </summary>
    ~FileHandle() { if (value != INVALID_HANDLE_VALUE) CloseHandle(value); }
    HANDLE value;
private:
    /// <summary>
    /// ハンドルの二重所有を防ぐため、コピーを禁止する。
    /// </summary>
    FileHandle(const FileHandle&);
    /// <summary>
    /// 代入によるハンドルの二重所有を防ぐ。
    /// </summary>
    FileHandle& operator=(const FileHandle&);
};

/// <summary>
/// INI の値の前後にある ASCII の空白とタブを取り除く。
/// </summary>
/// <param name="value">前後の空白とタブを除く文字列。</param>
/// <returns>
/// 整形後の文字列。
/// </returns>
std::wstring Trim(const std::wstring& value)
{
    const size_t start = value.find_first_not_of(L" \t");
    if (start == std::wstring::npos) return std::wstring();
    return value.substr(start, value.find_last_not_of(L" \t") - start + 1);
}

/// <summary>
/// INI のリストを分割し、呼び出し側で不正と判断できるように空の項目も残す。
/// </summary>
/// <param name="value">分割する INI の値。</param>
/// <param name="separator">区切り文字。</param>
/// <returns>
/// 各項目の前後の空白とタブを除いたリスト。空の項目も含む。
/// </returns>
std::vector<std::wstring> Split(const std::wstring& value, wchar_t separator)
{
    std::vector<std::wstring> items;
    size_t start = 0;
    for (;;) {
        const size_t end = value.find(separator, start);
        items.push_back(Trim(value.substr(start, end == std::wstring::npos ? end : end - start)));
        if (end == std::wstring::npos) return items;
        start = end + 1;
    }
}

/// <summary>
/// CR、LF、CRLF を区切りとして INI を1行読み取る。
/// </summary>
/// <param name="text">INI 全体の文字列。</param>
/// <param name="offset">次に読む位置。読み取った行の区切りの後まで進める。</param>
/// <param name="line">前後の空白とタブを除いた行の格納先。</param>
/// <returns>
/// 1 行読み込んだ場合は true、既に末尾なら false。
/// </returns>
bool NextLine(const std::wstring& text, size_t& offset, std::wstring& line)
{
    if (offset == text.size()) return false;
    const size_t end = text.find_first_of(L"\r\n", offset);
    line = Trim(text.substr(offset, end == std::wstring::npos ? end : end - offset));
    offset = end == std::wstring::npos ? text.size() : end + 1;
    if (end != std::wstring::npos && text[end] == L'\r' && offset < text.size() &&
        text[offset] == L'\n') ++offset;
    return true;
}

/// <summary>
/// 空行と、行全体をコメントとする行を識別する。
/// </summary>
/// <param name="line">前後の空白とタブを除いた行。</param>
/// <returns>
/// 空行か、セミコロンまたは # で始まる行なら true。
/// </returns>
bool IgnoreLine(const std::wstring& line)
{
    return line.empty() || line[0] == L';' || line[0] == L'#';
}

/// <summary>
/// INI の値が範囲内の符号なし10進整数であることを検証して代入する。
/// </summary>
/// <param name="value">検証する INI の値。</param>
/// <param name="min">許容する最小値。</param>
/// <param name="max">許容する最大値。</param>
/// <param name="result">検証済みの整数の格納先。</param>
/// <returns>
/// 変換に成功し、範囲内であれば true。
/// </returns>
bool Number(const std::wstring& value, int min, int max, int& result)
{
    if (value.empty() || value.find_first_not_of(L"0123456789") != std::wstring::npos) return false;
    const unsigned long parsed = wcstoul(value.c_str(), NULL, 10);
    if (parsed < static_cast<unsigned long>(min) || parsed > static_cast<unsigned long>(max)) return false;
    result = static_cast<int>(parsed);
    return true;
}

/// <summary>
/// ファイル指定の上限を MiB からバイト数に変換する。
/// 文字コード変換が受け取れる int の範囲内に収める。
/// </summary>
bool MaxFileInputBytes(const std::wstring& value, DWORD& bytes)
{
    const int bytesPerMiB = 1024 * 1024;
    int limit;
    if (!Number(value, 1, INT_MAX / bytesPerMiB, limit)) return false;
    bytes = static_cast<DWORD>(limit) * bytesPerMiB;
    return true;
}

/// <summary>
/// ホストのロケールにかかわらず、ピリオドを小数点として読み取る。
/// </summary>
/// <param name="value">検証する INI の値。</param>
/// <param name="min">許容する最小値。</param>
/// <param name="max">許容する最大値。</param>
/// <param name="result">検証済みの数値の格納先。</param>
/// <returns>
/// 変換に成功し、範囲内であれば true。
/// </returns>
bool Decimal(const std::wstring& value, double min, double max, float& result)
{
    _locale_t locale = _create_locale(LC_NUMERIC, "C");
    if (!locale) return false;
    wchar_t* end;
    const double parsed = _wcstod_l(value.c_str(), &end, locale);
    _free_locale(locale);
    if (end == value.c_str() || *end || !(parsed >= min && parsed <= max)) return false;
    result = static_cast<float>(parsed);
    return true;
}

/// <summary>
/// INI の描画モード名を DirectWrite の定数に変換する。
/// </summary>
/// <param name="value">INI に指定された描画モード名。</param>
/// <param name="result">対応する DirectWrite の定数の格納先。</param>
/// <returns>
/// 名前が認識できた場合は true。
/// </returns>
bool RenderingMode(const std::wstring& value, DWRITE_RENDERING_MODE& result)
{
    struct Mode { const wchar_t* name; DWRITE_RENDERING_MODE mode; };
    const Mode modes[] = {
        { L"Default", DWRITE_RENDERING_MODE_DEFAULT },
        { L"Natural", DWRITE_RENDERING_MODE_NATURAL },
        { L"NaturalSymmetric", DWRITE_RENDERING_MODE_NATURAL_SYMMETRIC },
        { L"Aliased", DWRITE_RENDERING_MODE_ALIASED }
    };
    for (size_t i = 0; i < _countof(modes); ++i) {
        if (Equal(value, modes[i].name)) {
            result = modes[i].mode;
            return true;
        }
    }
    return false;
}

/// <summary>
/// カンマ区切りの拡張子を正規化する。旧設定では重複の最初の値を残す。
/// </summary>
/// <param name="value">カンマ区切りの拡張子一覧。空文字列は空の一覧を表す。</param>
/// <param name="extensions">検証済みの拡張子の格納先。</param>
/// <param name="repeated">重複をエラーにする場合は、その拡張子の格納先。旧設定では nullptr。</param>
/// <returns>
/// 全項目が有効なら true。
/// </returns>
bool ExtensionList(const std::wstring& value, std::vector<std::wstring>& extensions,
                   std::wstring* repeated = nullptr)
{
    std::vector<std::wstring> items;
    if (!value.empty()) items = Split(value, L',');
    std::vector<std::wstring> result;
    for (size_t i = 0; i < items.size(); ++i) {
        std::wstring& item = items[i];
        if (item.compare(0, 2, L"*.") == 0) item.erase(0, 2);
        else if (!item.empty() && item[0] == L'.') item.erase(0, 1);
        if (item.empty() || item.find_first_not_of(
            L"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-+") != std::wstring::npos) return false;
        bool duplicate = false;
        for (size_t j = 0; j < result.size(); ++j) duplicate = duplicate || Equal(result[j], item);
        if (duplicate && repeated) {
            *repeated = item;
            return false;
        }
        if (!duplicate) result.push_back(item);
    }
    extensions.swap(result);
    return true;
}

/// <summary>
/// ユーザー指定の文字コードを優先し、未指定の候補を既定順で末尾に追加する。
/// </summary>
/// <param name="value">カンマ区切りの文字コード名。</param>
/// <param name="priority">解決した優先順の格納先。</param>
/// <returns>
/// 全項目が自動判定候補として有効なら true。
/// </returns>
bool PriorityList(const std::wstring& value, std::vector<Encoding>& priority)
{
    const std::vector<std::wstring> items = Split(value, L',');
    std::vector<Encoding> result;
    for (size_t i = 0; i < items.size(); ++i) {
        const Encoding encoding = ParseEncoding(items[i]);
        if (encoding == InvalidEncoding || encoding == Auto) return false;
        if (std::find(result.begin(), result.end(), encoding) == result.end()) result.push_back(encoding);
    }
    std::vector<Encoding> defaults;
    DefaultEncodingPriority(defaults);
    for (size_t i = 0; i < defaults.size(); ++i) {
        if (std::find(result.begin(), result.end(), defaults[i]) == result.end()) result.push_back(defaults[i]);
    }
    priority.swap(result);
    return true;
}

/// <summary>
/// ページ番号の位置を表す7種類の名前を解釈する。
/// </summary>
/// <param name="value">INI に指定された位置の名前。</param>
/// <param name="result">配置を表す値の格納先。</param>
/// <returns>
/// 名前が認識できた場合は true。
/// </returns>
bool ParsePageNumberPosition(const std::wstring& value, PageNumberPosition& result)
{
    struct Position { const wchar_t* name; PageNumberPosition value; };
    const Position positions[] = {
        { L"None", PageNumberPosition::None },
        { L"TopLeft", PageNumberPosition::TopLeft },
        { L"TopCenter", PageNumberPosition::TopCenter },
        { L"TopRight", PageNumberPosition::TopRight },
        { L"BottomLeft", PageNumberPosition::BottomLeft },
        { L"BottomCenter", PageNumberPosition::BottomCenter },
        { L"BottomRight", PageNumberPosition::BottomRight }
    };
    for (size_t i = 0; i < _countof(positions); ++i) {
        if (Equal(value, positions[i].name)) {
            result = positions[i].value;
            return true;
        }
    }
    return false;
}

/// <summary>
/// HTML の追加スタイルシートの INI キーと設定上の格納先。
/// </summary>
struct StylesheetField {
    const wchar_t* key;
    std::wstring Settings::*path;
};

/// <summary>
/// ファイルの出所を保持して解決する HTML 専用のパス設定。
/// </summary>
constexpr StylesheetField stylesheetFields[] = {
    { L"HtmlDefaultStylesheet", &Settings::htmlDefaultStylesheet },
    { L"HtmlOverrideStylesheet", &Settings::htmlOverrideStylesheet }
};


/// <summary>
/// 採用した文書設定を検証して適用し、未定義のキーは読み飛ばす。
/// </summary>
/// <param name="key">解決済みの設定キー。</param>
/// <param name="value">解決済みのキーの値。</param>
/// <param name="settings">設定の適用先。</param>
/// <returns>
/// 値を適用したか、未定義のキーを読み飛ばした場合は true。既知のキーの値が不正なら false。
/// </returns>
bool DocumentOption(const std::wstring& key, const std::wstring& value, Settings& settings)
{
    for (const auto& field : stylesheetFields) {
        if (Equal(key, field.key)) {
            settings.*field.path = ResourceRelativePath(value);
            return value.empty() || !(settings.*field.path).empty();
        }
    }
    if (Equal(key, L"Encoding")) {
        settings.encoding = ParseEncoding(value);
        return settings.encoding != InvalidEncoding;
    }
    if (Equal(key, L"FontFamily")) {
        std::vector<std::wstring> fonts = Split(value, L',');
        for (size_t i = 0; i < fonts.size(); ++i) {
            std::wstring& font = fonts[i];
            if (font.size() >= 2 && font[0] == L'"' && font[font.size() - 1] == L'"')
                font = font.substr(1, font.size() - 2);
            if (font.empty()) return false;
        }
        settings.fonts.swap(fonts);
    }
    if (Equal(key, L"FontSize")) return Number(value, 1, 16384, settings.fontSize);
    if (Equal(key, L"FontWeight")) return Number(value, 1, 999, settings.fontWeight);
    if (Equal(key, L"LineSpacing")) return Number(value, 0, 16384, settings.lineSpacing);
    if (Equal(key, L"WritingDirection")) {
        settings.vertical = Equal(value, L"Vertical");
        return settings.vertical || Equal(value, L"Horizontal");
    }
    if (Equal(key, L"DisableVpal")) {
        settings.disableVpal = Equal(value, L"On");
        return settings.disableVpal || Equal(value, L"Off");
    }
    if (Equal(key, L"DisableVkna")) {
        settings.disableVkna = Equal(value, L"On");
        return settings.disableVkna || Equal(value, L"Off");
    }
    if (Equal(key, L"TateChuYoko")) {
        settings.tateChuYoko = Equal(value, L"On");
        return settings.tateChuYoko || Equal(value, L"Off");
    }
    if (Equal(key, L"AozoraRuby")) {
        settings.aozoraRuby = Equal(value, L"On");
        return settings.aozoraRuby || Equal(value, L"Off");
    }
    if (Equal(key, L"RubySizePercent")) return Number(value, 1, 100, settings.rubySizePercent);
    if (Equal(key, L"WordWrapping")) {
        settings.characterWrap = Equal(value, L"Character");
        return settings.characterWrap || Equal(value, L"Standard");
    }
    if (Equal(key, L"RenderingMode")) return RenderingMode(value, settings.renderingMode);
    if (Equal(key, L"EnhancedContrast")) {
        if (Equal(value, L"Auto")) {
            settings.enhancedContrast = -1.0f;
            return true;
        }
        return Decimal(value, 0, FLT_MAX, settings.enhancedContrast);
    }
    if (Equal(key, L"GrayscaleContrast")) return Decimal(value, 0, FLT_MAX, settings.grayscaleContrast);
    if (Equal(key, L"ClearTypeLevel")) return Decimal(value, 0, 1, settings.clearTypeLevel);
    if (Equal(key, L"Gamma")) {
        if (Equal(value, L"Auto")) {
            settings.gamma = 0;
            return true;
        }
        return Decimal(value, 0, 256, settings.gamma) && settings.gamma > 0;
    }
    if (Equal(key, L"TextColor")) return ParseRgbColor(value, settings.textColor);
    if (Equal(key, L"BackgroundColor")) return ParseRgbColor(value, settings.backgroundColor);
    if (Equal(key, L"EncodingPriority")) return PriorityList(value, settings.priority);
    if (Equal(key, L"PageNumberPosition")) return ParsePageNumberPosition(value, settings.pageNumberPosition);
    if (Equal(key, L"PageNumberFormat")) {
        if (value.empty() || value.find_first_of(L"\r\n\v\f\x0085\x2028\x2029") != std::wstring::npos) return false;
        settings.pageNumberFormat = value;
        return true;
    }
    if (Equal(key, L"PageNumberFontSize")) {
        if (Equal(value, L"Auto")) {
            settings.pageNumberFontSize = 0;
            return true;
        }
        return Number(value, 1, 16384, settings.pageNumberFontSize);
    }
    if (Equal(key, L"PageNumberMargin")) return Number(value, 0, 16384, settings.pageNumberMargin);
    if (Equal(key, L"Width")) return Number(value, 1, 16384, settings.width);
    if (Equal(key, L"Height")) return Number(value, 1, 16384, settings.height);
    if (Equal(key, L"MarginLeft")) return Number(value, 0, 16384, settings.left);
    if (Equal(key, L"MarginTop")) return Number(value, 0, 16384, settings.top);
    if (Equal(key, L"MarginRight")) return Number(value, 0, 16384, settings.right);
    if (Equal(key, L"MarginBottom")) return Number(value, 0, 16384, settings.bottom);
    return true;
}

/// <summary>
/// UTF-16 のファイル名またはパターンを Unicode コードポイント1つ分進める。
/// </summary>
/// <param name="value">UTF-16 の文字列。</param>
/// <param name="offset">現在のコード単位の位置。</param>
/// <returns>
/// 現在の文字の直後の位置。サロゲートペアは2コード単位進める。
/// </returns>
size_t NextCharacter(const std::wstring& value, size_t offset)
{
    const wchar_t first = value[offset++];
    if (first >= 0xd800 && first <= 0xdbff && offset < value.size() &&
        value[offset] >= 0xdc00 && value[offset] <= 0xdfff) ++offset;
    return offset;
}

/// <summary>
/// 大文字・小文字を区別せず、アスタリスクと疑問符を含むパターンでファイル名を照合する。
/// </summary>
/// <param name="pattern">アスタリスクと疑問符を使用できるファイル名パターン。</param>
/// <param name="filename">照合するファイル名。</param>
/// <returns>
/// ファイル名がパターン全体に一致する場合は true。
/// </returns>
bool Matches(const std::wstring& pattern, const std::wstring& filename)
{
    size_t p = 0, f = 0, star = std::wstring::npos, retry = 0;
    while (f < filename.size()) {
        if (p < pattern.size() && pattern[p] == L'*') {
            // 照合に失敗したら、直前のアスタリスクにさらに1文字割り当てて再試行する。
            star = ++p;
            retry = f;
            continue;
        }
        const size_t nextFile = NextCharacter(filename, f);
        if (p < pattern.size()) {
            const size_t nextPattern = NextCharacter(pattern, p);
            if (pattern[p] == L'?' ||
                CompareStringOrdinal(pattern.c_str() + p, static_cast<int>(nextPattern - p),
                                     filename.c_str() + f, static_cast<int>(nextFile - f),
                                     TRUE) == CSTR_EQUAL) {
                p = nextPattern;
                f = nextFile;
                continue;
            }
        }
        if (star == std::wstring::npos) return false;
        p = star;
        f = retry = NextCharacter(filename, retry);
    }
    while (p < pattern.size() && pattern[p] == L'*') ++p;
    return p == pattern.size();
}

/// <summary>
/// 設定キーを大文字・小文字を区別せずに並べる比較関数。
/// </summary>
struct IniKeyLess {
    /// <summary>
    /// 設定名の照合と同じ、大文字・小文字を区別しない順序で INI のキーを扱う。
    /// </summary>
    /// <param name="a">比較するキー。</param>
    /// <param name="b">比較対象のキー。</param>
    /// <returns>
    /// 大文字・小文字を無視した順序で a が b より前に来る場合は true。
    /// </returns>
    bool operator()(const std::wstring& a, const std::wstring& b) const
    {
        return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_LESS_THAN;
    }
};

/// <summary>
/// 同一セクションから採用したキーと値を保持する。
/// </summary>
typedef std::map<std::wstring, std::wstring, IniKeyLess> IniValues;

/// <summary>
/// 解析したセクション名、任意のファイル名パターン、適用候補の値。
/// </summary>
struct IniSection {
    std::wstring name;
    std::wstring pattern;
    IniValues values;

    bool IsCommonDocument() const
    {
        return pattern.empty() && Equal(name, L"Document");
    }
};

/// <summary>
/// セクションの出現順を保つ INI 文書。重複する値の優先順を決めるときに使う。
/// </summary>
typedef std::vector<IniSection> Ini;

/// <summary>
/// フォームで変更する値と、値を追加できるセクションの位置を一度の解析で取得する。
/// </summary>
struct IniLocation {
    const wchar_t* section;
    std::wstring key;
    size_t sectionEnd;
    size_t valueStart;
    size_t valueLength;
};

/// <summary>
/// UTF-16 に変換済みの INI を解析する。必要に応じて構文エラーの行と編集位置を返す。
/// </summary>
/// <param name="text">INI の本文。</param>
/// <param name="ini">解析したセクションの格納先。</param>
/// <param name="errorLine">エラー行の格納先。不要なら NULL。</param>
/// <param name="location">編集するキーの位置を取得する場合に指定。</param>
/// <returns>
/// INI の構文が正しければ Success。
/// </returns>
Result ParseIni(const std::wstring& text, Ini& ini, size_t* errorLine = NULL, IniLocation* location = NULL)
{
    size_t offset = 0, lineNumber = 0;
    bool inTarget = false;
    bool commonDocument = false;
    std::wstring line;
    for (;;) {
        const size_t lineStart = offset;
        if (!NextLine(text, offset, line)) return Success;
        ++lineNumber;
        if (IgnoreLine(line)) continue;
        if (line[0] == L'[') {
            if (line[line.size() - 1] != L']') break;
            const std::wstring heading = Trim(line.substr(1, line.size() - 2));
            const size_t separator = heading.find(L':');
            IniSection section;
            section.name = Trim(heading.substr(0, separator));
            if (section.name.empty()) break;
            if (separator != std::wstring::npos) {
                section.pattern = Trim(heading.substr(separator + 1));
                if (section.pattern.empty()) break;
            }
            commonDocument = section.IsCommonDocument();
            inTarget = location && section.pattern.empty() && Equal(section.name, location->section) &&
                       (!commonDocument || location->sectionEnd == std::wstring::npos);
            if (inTarget) location->sectionEnd = offset;
            ini.push_back(std::move(section));
            continue;
        }

        const size_t separator = line.find(L'=');
        if (separator == std::wstring::npos || ini.empty()) break;
        const std::wstring key = Trim(line.substr(0, separator));
        if (key.empty()) break;
        const std::wstring value = Trim(line.substr(separator + 1));
        bool effective = true;
        if (commonDocument)
            effective = ini.back().values.emplace(key, value).second;
        else
            ini.back().values[key] = value;
        if (effective && inTarget && Equal(key, location->key)) {
            // 等号の後の空白と行末の空白は、値を差し替えるときに保持する。
            size_t start = text.find(L'=', lineStart) + 1;
            while (start < offset && (text[start] == L' ' || text[start] == L'\t')) ++start;
            location->valueStart = start;
            location->valueLength = value.size();
        }
    }
    if (errorLine) *errorLine = lineNumber;
    return InvalidData;
}

/// <summary>
/// 省略可能な UTF-8 の INI を読み、既存の読み込み規則で解析する。
/// </summary>
/// <param name="path">INI ファイルのパス。</param>
/// <param name="ini">解析したセクションの格納先。</param>
/// <returns>
/// 読み込みと解析に成功した場合、またはファイルが存在しない場合は Success。
/// </returns>
Result ReadIni(const std::wstring& path, Ini& ini)
{
    std::vector<char> bytes;
    bool missing = false;
    const Result status = ReadBytes(path, bytes, missing);
    if (status != Success) return missing ? Success : status;
    std::wstring text;
    return DecodeUtf8(bytes, text) ? ParseIni(text, ini) : InvalidData;
}

/// <summary>
/// 対象ファイルに一致する設定を記載順に追加してから、通常の Document の値を補う。
/// </summary>
/// <param name="ini">読み込み済みの INI セクション。</param>
/// <param name="filename">パターンと照合するファイル名。ファイル別 INI の場合は NULL。</param>
/// <param name="values">値を追加するマップ。先に取得したキーは上書きしない。</param>
void CollectDocumentValues(const Ini& ini, const std::wstring* filename, IniValues& values)
{
    // ファイル別 INI には照合用のファイル名を渡さないため、通常の Document だけが対象となる。
    if (filename) {
        for (const auto& section : ini) {
            if (Equal(section.name, L"Document") && !section.pattern.empty() &&
                Matches(section.pattern, *filename)) {
                values.insert(section.values.begin(), section.values.end());
            }
        }
    }
    for (const auto& section : ini) {
        if (section.IsCommonDocument()) {
            values.insert(section.values.begin(), section.values.end());
            break;
        }
    }
}

/// <summary>
/// SPI の INI から、ファイル名指定のない Plugin セクションのキーを集める。
/// </summary>
/// <param name="ini">SPI の INI から読み取ったセクション。</param>
/// <returns>
/// 同じキーがあれば後のセクションを優先した Plugin の設定値。
/// </returns>
IniValues PluginValues(const Ini& ini)
{
    IniValues values;
    for (Ini::const_reverse_iterator section = ini.rbegin(); section != ini.rend(); ++section) {
        if (Equal(section->name, L"Plugin") && section->pattern.empty())
            values.insert(section->values.begin(), section->values.end());
    }
    return values;
}

/// <summary>
/// 上書き用の拡張子を正規化し、パス区切りなどファイル名に使えない文字を拒否する。
/// </summary>
/// <param name="value">ファイル別またはフォルダー INI 用に指定された拡張子。</param>
/// <param name="extension">先頭のピリオドを含む拡張子の格納先。</param>
/// <returns>
/// 指定が有効なら true。
/// </returns>
bool IniExtension(const std::wstring& value, std::wstring& extension)
{
    const size_t start = !value.empty() && value[0] == L'.' ? 1 : 0;
    if (value.size() <= start || value[value.size() - 1] == L'.' ||
        value.find_first_of(L"\\/:*?\"<>|") != std::wstring::npos) return false;
    extension = L"." + value.substr(start);
    return true;
}

/// <summary>
/// 余白の内側に本文領域があり、ページの総画素数が上限内に収まるかを調べる。
/// </summary>
/// <param name="settings">検証するページ設定。</param>
/// <returns>
/// 寸法と余白の組み合わせが有効であれば true。
/// </returns>
bool ValidPageDimensions(const Settings& settings)
{
    return settings.left + settings.right < settings.width &&
        settings.top + settings.bottom < settings.height &&
        static_cast<ULONGLONG>(settings.width) * settings.height <= 32ULL * 1024 * 1024;
}

}

Settings::Settings() : encoding(Auto), width(1080), height(1440), left(64), top(64),
    right(64), bottom(64), fontSize(24), fontWeight(DWRITE_FONT_WEIGHT_NORMAL), lineSpacing(8),
    vertical(false), tateChuYoko(true), disableVpal(true), disableVkna(false),
    aozoraRuby(false), characterWrap(false), rubySizePercent(50),
    textColor(0x000000), backgroundColor(0xffffff),
    renderingMode(DWRITE_RENDERING_MODE_DEFAULT), enhancedContrast(-1.0f), grayscaleContrast(1.5f),
    clearTypeLevel(0.0f), gamma(0.0f), pageNumberFormat(L"{page} / {pages}"),
    pageNumberPosition(PageNumberPosition::None), pageNumberFontSize(0), pageNumberMargin(12)
{
    fonts.push_back(L"Yu Gothic");
    DefaultEncodingPriority(priority);
}

bool ParseRgbColor(const std::wstring& value, DWORD& result)
{
    if (value.size() != 7 || value[0] != L'#' ||
        value.find_first_not_of(L"0123456789abcdefABCDEF", 1) != std::wstring::npos) return false;
    result = wcstoul(value.c_str() + 1, NULL, 16);
    return true;
}


bool IsDocumentResourceFile(HANDLE file)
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

Result ReadBytes(const std::wstring& path, std::vector<char>& bytes, bool& missing,
                 FILETIME* lastWrite, DWORD maxBytes, bool resource)
{
    missing = false;
    FileHandle file(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
                                NULL, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, NULL));
    if (file.value == INVALID_HANDLE_VALUE) {
        const DWORD error = GetLastError();
        missing = error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
        return ReadError;
    }
    if (resource && !IsDocumentResourceFile(file.value)) return ReadError;
    LARGE_INTEGER length;
    if (!GetFileSizeEx(file.value, &length)) return ReadError;
    if (length.QuadPart < 0 || length.QuadPart > maxBytes) return InvalidData;
    const DWORD size = static_cast<DWORD>(length.QuadPart);
    bytes.resize(size);
    DWORD read = 0;
    if (size && (!ReadFile(file.value, &bytes[0], size, &read, NULL) || read != size)) return ReadError;
    if (lastWrite && !GetFileTime(file.value, NULL, NULL, lastWrite)) *lastWrite = FILETIME();
    return Success;
}

bool WriteBytesAtomically(const std::wstring& path, const void* bytes, DWORD size, bool replace)
{
    GUID id;
    wchar_t suffix[40];
    if (FAILED(CoCreateGuid(&id)) || !StringFromGUID2(id, suffix, _countof(suffix))) return false;

    const std::wstring temporary = path + L"." + suffix + L".tmp";
    HANDLE file = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    const BOOL saved = WriteFile(file, bytes, size, &written, NULL) && written == size && FlushFileBuffers(file);
    CloseHandle(file);
    if (saved && MoveFileExW(temporary.c_str(), path.c_str(),
        MOVEFILE_WRITE_THROUGH | (replace ? MOVEFILE_REPLACE_EXISTING : 0))) return true;

    DeleteFileW(temporary.c_str());
    return false;
}

std::wstring FullPath(const std::wstring& path)
{
    if (path.empty()) return path;
    const DWORD required = GetFullPathNameW(path.c_str(), 0, NULL, NULL);
    if (!required) return std::wstring();
    std::wstring result(required, L'\0');
    const DWORD length = GetFullPathNameW(path.c_str(), required, &result[0], NULL);
    if (!length || length >= required) return std::wstring();
    result.resize(length);
    return result;
}

std::wstring AnsiPath(LPCSTR path)
{
    if (!path || !*path) return std::wstring();
    const int length = MultiByteToWideChar(CP_ACP, MB_ERR_INVALID_CHARS, path, -1, NULL, 0);
    if (!length) return std::wstring();
    std::wstring result(length, L'\0');
    if (!MultiByteToWideChar(CP_ACP, MB_ERR_INVALID_CHARS, path, -1, &result[0], length)) return std::wstring();
    result.resize(length - 1);
    return result;
}

bool Equal(const std::wstring& a, const std::wstring& b)
{
    return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_EQUAL;
}

bool SupportsExtension(const std::vector<std::wstring>& extensions, const std::wstring& path)
{
    const size_t dot = path.find_last_of(L'.');
    const size_t slash = path.find_last_of(L"\\/");
    if (dot == std::wstring::npos || (slash != std::wstring::npos && dot < slash)) return false;
    const std::wstring suffix = path.substr(dot + 1);
    for (size_t i = 0; i < extensions.size(); ++i) {
        if (Equal(extensions[i], suffix)) return true;
    }
    return false;
}

namespace {

/// <summary>
/// 形式ごとの INI キーと、対応する拡張子一覧。
/// </summary>
struct ExtensionField {
    const wchar_t* key;
    DocumentFormat format;
    std::vector<std::wstring> PluginSettings::*values;
};

/// <summary>
/// Susie への登録順に並べた形式別の拡張子設定。
/// </summary>
const ExtensionField extensionFields[] = {
    { L"PlainTextExtensions", DocumentFormat::PlainText, &PluginSettings::plainTextExtensions },
    { L"MarkdownExtensions", DocumentFormat::Markdown, &PluginSettings::markdownExtensions },
    { L"HtmlExtensions", DocumentFormat::Html, &PluginSettings::htmlExtensions }
};

/// <summary>
/// 旧 Extensions の値を形式別に分ける。形式別の指定がある欄には旧設定を使わない。
/// </summary>
bool ReadLegacyExtensions(const IniValues& plugin, PluginSettings& settings)
{
    const auto entry = plugin.find(L"Extensions");
    if (entry == plugin.end()) return true;

    bool needed = false;
    for (const auto& field : extensionFields)
        if (plugin.find(field.key) == plugin.end()) needed = true;
    if (!needed) return true;

    std::vector<std::wstring> legacy;
    if (entry->second.empty() || !ExtensionList(entry->second, legacy)) return false;
    settings.plainTextExtensions.clear();
    settings.markdownExtensions.clear();
    settings.htmlExtensions.clear();
    for (const auto& extension : legacy) {
        if (Equal(extension, L"md")) {
            settings.markdownExtensions.push_back(extension);
        } else if (Equal(extension, L"html") || Equal(extension, L"htm")) {
            settings.htmlExtensions.push_back(extension);
        } else {
            settings.plainTextExtensions.push_back(extension);
        }
    }
    return true;
}

/// <summary>
/// UI と実行時が同じ形式判定を使えるよう、形式別の拡張子と重複を検証する。
/// </summary>
bool ReadExtensions(const IniValues& plugin, PluginSettings& settings, SpiIniError& error)
{
    PluginSettings parsed;
    if (!ReadLegacyExtensions(plugin, parsed)) {
        error = { SpiIniErrorType::PluginValue, 0, L"Extensions" };
        return false;
    }
    for (const auto& field : extensionFields) {
        const auto entry = plugin.find(field.key);
        if (entry == plugin.end()) continue;
        std::wstring repeated;
        if (!ExtensionList(entry->second, parsed.*field.values, &repeated)) {
            error = repeated.empty() ? SpiIniError{ SpiIniErrorType::PluginValue, 0, field.key }
                : SpiIniError{ SpiIniErrorType::DuplicateExtension, 0, field.key, repeated };
            return false;
        }
    }
    for (size_t i = 0; i < _countof(extensionFields); ++i) {
        const auto& field = extensionFields[i];
        for (const auto& extension : parsed.*field.values) {
            for (size_t j = 0; j < i; ++j) {
                const auto& other = extensionFields[j];
                const auto& list = parsed.*other.values;
                if (std::any_of(list.begin(), list.end(), [&extension](const std::wstring& candidate) {
                    return Equal(extension, candidate);
                })) {
                    error = { SpiIniErrorType::DuplicateExtension, 0, field.key, extension, other.key };
                    return false;
                }
            }
        }
    }

    for (const auto& field : extensionFields)
        settings.*field.values = std::move(parsed.*field.values);
    return true;
}

}

DocumentFormat FormatForPath(const PluginSettings& settings, const std::wstring& path)
{
    for (const auto& field : extensionFields)
        if (SupportsExtension(settings.*field.values, path)) return field.format;
    return DocumentFormat::Unsupported;
}

bool ReadSpiIniValues(const std::wstring& text, bool plugin, const std::vector<std::wstring>& keys,
                      std::vector<std::wstring>& values)
{
    Ini ini;
    if (values.size() != keys.size() || ParseIni(text, ini) != Success) return false;
    IniValues effective;
    if (plugin) {
        effective = PluginValues(ini);
        PluginSettings legacy;
        if (effective.find(L"Extensions") != effective.end() && ReadLegacyExtensions(effective, legacy)) {
            for (const auto& field : extensionFields) {
                std::wstring value;
                for (const auto& extension : legacy.*field.values) {
                    if (!value.empty()) value += L',';
                    value += extension;
                }
                effective.emplace(field.key, std::move(value));
            }
        }
    } else {
        CollectDocumentValues(ini, NULL, effective);
    }
    for (size_t i = 0; i < keys.size(); ++i) {
        const IniValues::const_iterator value = effective.find(keys[i]);
        if (value != effective.end()) values[i] = value->second;
    }
    return true;
}

bool UpdateSpiIniValue(std::wstring& text, bool plugin, const std::wstring& key, const std::wstring& value)
{
    Ini ini;
    if (value.find_first_of(L"\r\n") != std::wstring::npos) return false;
    IniLocation location = { plugin ? L"Plugin" : L"Document", key,
        std::wstring::npos, std::wstring::npos, 0 };
    if (ParseIni(text, ini, NULL, &location) != Success) return false;
    if (location.valueStart != std::wstring::npos) {
        text.replace(location.valueStart, location.valueLength, value);
        return true;
    }

    const size_t end = text.find_first_of(L"\r\n");
    const wchar_t* newline = L"\r\n";
    if (end != std::wstring::npos) {
        if (text[end] == L'\n') newline = L"\n";
        else if (end + 1 == text.size() || text[end + 1] != L'\n') newline = L"\r";
    }
    const std::wstring entry = key + L"=" + value + newline;
    const size_t insert = location.sectionEnd;
    if (insert != std::wstring::npos) {
        if (text[insert - 1] == L'\r' || text[insert - 1] == L'\n') text.insert(insert, entry);
        else text.append(newline).append(entry);
    } else {
        if (!text.empty() && text.back() != L'\r' && text.back() != L'\n') text += newline;
        if (!text.empty()) text += newline;
        text.append(L"[").append(location.section).append(L"]").append(newline).append(entry);
    }
    return true;
}

bool ValidateSpiIni(const std::wstring& text, PluginSettings& pluginSettings,
                    SpiIniError& error, Settings* documentSettings)
{
    Ini ini;
    size_t errorLine = 0;
    if (ParseIni(text, ini, &errorLine) != Success) {
        error = { SpiIniErrorType::Syntax, errorLine, std::wstring() };
        return false;
    }
    PluginSettings configured;
    const IniValues plugin = PluginValues(ini);
    if (!ReadExtensions(plugin, configured, error)) return false;
    for (IniValues::const_iterator option = plugin.begin(); option != plugin.end(); ++option) {
        std::wstring extension;
        bool valid = true;
        if (Equal(option->first, L"FileIniExtension") || Equal(option->first, L"FolderIniExtension"))
            valid = IniExtension(option->second, extension);
        else if (Equal(option->first, L"StrictGetFileDestination")) {
            configured.strictGetFileDestination = Equal(option->second, L"On");
            valid = configured.strictGetFileDestination || Equal(option->second, L"Off");
        } else if (Equal(option->first, L"MaxFileInputMiB")) {
            DWORD bytes;
            valid = MaxFileInputBytes(option->second, bytes);
        } else if (Equal(option->first, L"MaxMemoryArchiveCount") ||
                   Equal(option->first, L"MaxMemoryArchiveTotalMiB")) {
            int limit;
            valid = Number(option->second, 1, INT_MAX, limit);
        }
        if (!valid) {
            error = { SpiIniErrorType::PluginValue, 0, option->first };
            return false;
        }
    }

    Document sample;
    IniValues effective;
    CollectDocumentValues(ini, NULL, effective);
    for (IniValues::const_iterator option = effective.begin(); option != effective.end(); ++option) {
        if (!DocumentOption(option->first, option->second, sample.settings)) {
            error = { SpiIniErrorType::DocumentValue, 0, option->first };
            return false;
        }
    }
    // 空の文書でも、本文1行とページ番号欄が入る高さを実際のフォントで検証する。
    if (!ValidPageDimensions(sample.settings) || Paginate(sample) == InvalidData) {
        error = { SpiIniErrorType::PageDimensions, 0, std::wstring() };
        return false;
    }
    if (documentSettings) *documentSettings = std::move(sample.settings);
    pluginSettings = std::move(configured);
    return true;
}

Result ReadPluginSettings(const std::wstring& spiIniPath, PluginSettings& settings)
{
    Ini spi;
    const Result status = ReadIni(spiIniPath, spi);
    if (status != Success) return status;
    const IniValues plugin = PluginValues(spi);
    const IniValues::const_iterator strict = plugin.find(L"StrictGetFileDestination");
    if (strict != plugin.end()) settings.strictGetFileDestination = Equal(strict->second, L"On");
    SpiIniError error = {};
    if (!ReadExtensions(plugin, settings, error)) return InvalidData;
    if (strict != plugin.end() && !settings.strictGetFileDestination && !Equal(strict->second, L"Off"))
        return InvalidData;
    return Success;
}

Result ReadDocumentSettings(const std::wstring& spiIniPath, const std::wstring& documentPath,
                            Settings& settings, InputLimits* inputLimits, DocumentFormat format)
{
    Ini spi;
    Result status = ReadIni(spiIniPath, spi);
    if (status != Success) return status;

    IniValues effective, stylesheetOrigins;
    const auto collect = [&](const Ini& ini, const std::wstring* name, const std::wstring& origin,
                             bool* rootBoundary = nullptr) {
        IniValues values;
        CollectDocumentValues(ini, name, values);
        if (rootBoundary) {
            // Root はこの INI の一致するセクションだけで判定し、次の階層には引き継がない。
            *rootBoundary = false;
            const auto root = values.find(L"Root");
            if (root != values.end()) {
                *rootBoundary = Equal(root->second, L"True");
                if (!*rootBoundary && !Equal(root->second, L"False")) return InvalidData;
                values.erase(root);
            }
        }
        // キーが最初に採用された INI を、CSS の相対パスの起点として控える。
        if (format == DocumentFormat::Html) {
            for (const auto& field : stylesheetFields) {
                if (values.find(field.key) != values.end())
                    stylesheetOrigins.emplace(field.key, origin);
            }
        }
        effective.insert(values.begin(), values.end());
        return Success;
    };
    std::wstring filename;
    InputLimits limits;
    const IniValues plugin = PluginValues(spi);
    if (!documentPath.empty()) {
        const auto maxFileInput = plugin.find(L"MaxFileInputMiB");
        if (maxFileInput != plugin.end() && !MaxFileInputBytes(maxFileInput->second, limits.fileBytes))
            return InvalidData;
        std::wstring fileExtension = L".axtxt";
        std::wstring folderExtension = L".axtxt";
        const IniValues::const_iterator fileOption = plugin.find(L"FileIniExtension");
        const IniValues::const_iterator folderOption = plugin.find(L"FolderIniExtension");
        if (fileOption != plugin.end() && !IniExtension(fileOption->second, fileExtension)) return InvalidData;
        if (folderOption != plugin.end() && !IniExtension(folderOption->second, folderExtension)) return InvalidData;

        const size_t separator = documentPath.find_last_of(L"\\/");
        const size_t nameStart = separator == std::wstring::npos ? 0 : separator + 1;
        filename = documentPath.substr(nameStart);
        // 先に取得した値を残し、優先度の低い設定はまだ値がないキーだけを補う。
        const std::wstring fileIniPath = documentPath + fileExtension;
        Ini file;
        status = ReadIni(fileIniPath, file);
        if (status != Success) return status;
        bool fileRoot;
        status = collect(file, nullptr, fileIniPath, &fileRoot);
        if (status != Success) return status;

        PCWSTR rootEnd;
        if (FAILED(PathCchSkipRoot(documentPath.c_str(), &rootEnd))) return InvalidData;
        const size_t rootLength = static_cast<size_t>(rootEnd - documentPath.c_str());
        if (!fileRoot) {
            // ドライブまたは UNC 共有のルートを含め、文書パスの表記どおりに親をたどる。
            for (size_t folderEnd = nameStart;;) {
                const std::wstring folderIniPath = documentPath.substr(0, folderEnd) + folderExtension;
                Ini folder;
                status = ReadIni(folderIniPath, folder);
                if (status != Success) return status;
                bool folderRoot;
                status = collect(folder, &filename, folderIniPath, &folderRoot);
                if (status != Success) return status;
                if (folderRoot || folderEnd <= rootLength) break;
                const size_t previous = documentPath.find_last_of(L"\\/", folderEnd - 2);
                if (previous == std::wstring::npos || previous + 1 < rootLength) break;
                folderEnd = previous + 1;
            }
        }
    } else {
        const auto count = plugin.find(L"MaxMemoryArchiveCount");
        const auto total = plugin.find(L"MaxMemoryArchiveTotalMiB");
        int limit;
        if (count != plugin.end()) {
            if (!Number(count->second, 1, INT_MAX, limit)) return InvalidData;
            limits.memoryArchiveCount = static_cast<size_t>(limit);
        }
        if (total != plugin.end()) {
            if (!Number(total->second, 1, INT_MAX, limit)) return InvalidData;
            limits.memoryArchiveBytes = static_cast<ULONGLONG>(limit) * (1024 * 1024);
        }
    }
    collect(spi, documentPath.empty() ? nullptr : &filename, spiIniPath);

    // 削除されたキーや検証途中の値が残らないよう、新しい設定を作ってから反映する。
    Settings resolved;
    for (const auto& field : stylesheetFields) {
        const auto value = effective.find(field.key);
        if (value == effective.end()) continue;
        if (format == DocumentFormat::Html) {
            if (!DocumentOption(field.key, value->second, resolved)) return InvalidData;
            auto& path = resolved.*field.path;
            if (!path.empty()) {
                const auto& iniPath = stylesheetOrigins.at(field.key);
                // 形式が正しくてもファイルパスに解決できない CSS は適用しない。
                path = FullPath(iniPath.substr(0, iniPath.find_last_of(L"\\/") + 1) + path);
            }
        }
        effective.erase(value);
    }
    for (const auto& key : effective) {
        if (!DocumentOption(key.first, key.second, resolved)) return InvalidData;
    }
    if (!ValidPageDimensions(resolved)) return InvalidData;
    settings = std::move(resolved);
    if (inputLimits) *inputLimits = limits;
    return Success;
}

}
