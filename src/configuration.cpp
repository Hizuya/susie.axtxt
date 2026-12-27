#include "configuration.h"
#include "resource.h"
#include <commctrl.h>
#include <commdlg.h>
#include <shlwapi.h>
#include <uxtheme.h>
#include <vssym32.h>
#include <float.h>
#include <locale.h>
#include <wrl/client.h>
#include <cstring>
#include <filesystem>
#include <memory>
#include <cwchar>
#include <new>
#include <stdexcept>

namespace axtxt {

std::wstring LoadSpiString(HINSTANCE module, UINT id)
{
    wchar_t* value = NULL;
    const int length = LoadStringW(module, id, reinterpret_cast<LPWSTR>(&value), 0);
    return length > 0 ? std::wstring(value, static_cast<size_t>(length)) : std::wstring();
}

namespace {

/// <summary>
/// 設定画面のエラーや警告を、指定した文字列リソースから表示する。
/// </summary>
/// <param name="owner">メッセージを表示するウィンドウの親。</param>
/// <param name="module">文字列リソースを持つ SPI のハンドル。</param>
/// <param name="id">表示する文字列の ID。</param>
/// <param name="icon">メッセージボックスのアイコン。</param>
/// <param name="detail">必要な場合は %1 に挿入する行番号やキー。</param>
void ShowSettingsMessage(HWND owner, HINSTANCE module, UINT id, UINT icon,
                         const std::wstring& detail = std::wstring())
{
    std::wstring text = LoadSpiString(module, id);
    const size_t argument = text.find(L"%1");
    if (argument != std::wstring::npos) text.replace(argument, 2, detail);
    const std::wstring title = LoadSpiString(module, IDS_AXTXT_SETTINGS_TITLE);
    MessageBoxW(owner, text.c_str(), title.c_str(), MB_OK | icon);
}

/// <summary>
/// スピンボタンで設定できる範囲、1回の増減量、表示する小数桁数。
/// </summary>
struct SpinRange {
    double minimum;
    double maximum;
    double step;
    int decimals;
};

/// <summary>
/// ページ寸法、文字サイズ、余白と太さに使う整数範囲。
/// </summary>
const SpinRange positivePixels = { 1, 16384, 1, 0 };
/// <summary>
/// 余白と行間に使うゼロ以上のピクセル範囲。
/// </summary>
const SpinRange nonnegativePixels = { 0, 16384, 1, 0 };
/// <summary>
/// DirectWrite に渡すフォントウェイトの整数範囲。
/// </summary>
const SpinRange fontWeights = { 1, 999, 1, 0 };
/// <summary>
/// 本文サイズに対するルビサイズの百分率に使う整数範囲。
/// </summary>
const SpinRange rubyPercent = { 1, 100, 1, 0 };

/// <summary>
/// 描画の小数設定に使う増減範囲。ガンマは手入力なら 0.1 未満も指定できる。
/// </summary>
const SpinRange contrasts = { 0, FLT_MAX, 0.1, 1 };
/// <summary>
/// RGB ClearType の強さを指定する範囲と増減単位。
/// </summary>
const SpinRange clearTypeLevels = { 0, 1, 0.05, 2 };
/// <summary>
/// スピン操作で扱うガンマの範囲。手入力では 0.1 未満も指定できる。
/// </summary>
const SpinRange gammaValues = { 0.1, 256, 0.1, 1 };

/// <summary>
/// 設定タブに表示するキー、説明、キー省略時の既定値、選択肢と補助入力。
/// </summary>
struct Field {
    const wchar_t* key;
    UINT label;
    const wchar_t* fallback;
    const wchar_t* choices;
    const SpinRange* spin;
    UINT picker;
    const wchar_t* displayChoices;
    bool checkBox; // チェックありは INI の On として扱う。
    UINT checkBoxCaption; // チェックボックスの左側の見出し。欄を共有するときは先頭だけに指定する。
    bool verticalOnly; // 横書きの間は値を保持して操作だけを無効にする。
    UINT unit; // 数値入力欄の右に表示する単位。
};

/// <summary>
/// 設定タブのタイトルと、フォームで編集できる項目。
/// </summary>
struct Page {
    UINT title;
    const Field* fields;
    size_t count;
};

/// <summary>
/// SPI にだけ適用するプラグイン設定。
/// </summary>
const Field pluginFields[] = {
    { L"PlainTextExtensions", IDS_AXTXT_LABEL_PLAIN_TEXT_EXTENSIONS, L"txt" },
    { L"MarkdownExtensions", IDS_AXTXT_LABEL_MARKDOWN_EXTENSIONS, L"md" },
    { L"HtmlExtensions", IDS_AXTXT_LABEL_HTML_EXTENSIONS, L"html,htm" },
    { L"FileIniExtension", IDS_AXTXT_LABEL_FILE_INI_EXTENSION, L".axtxt" },
    { L"FolderIniExtension", IDS_AXTXT_LABEL_FOLDER_INI_EXTENSION, L".axtxt" },
    { L"MaxFileInputMiB", IDS_AXTXT_LABEL_MAX_FILE_INPUT, L"32", NULL, NULL, 0, NULL,
      false, 0, false, IDS_AXTXT_UNIT_MIB },
    { L"MaxMemoryArchiveCount", IDS_AXTXT_LABEL_MAX_MEMORY_ARCHIVE_COUNT, L"8", NULL, NULL, 0, NULL,
      false, 0, false, IDS_AXTXT_UNIT_ARCHIVES },
    { L"MaxMemoryArchiveTotalMiB", IDS_AXTXT_LABEL_MAX_MEMORY_ARCHIVE_TOTAL, L"32", NULL, NULL, 0, NULL,
      false, 0, false, IDS_AXTXT_UNIT_MIB },
    { L"StrictGetFileDestination", IDS_AXTXT_CHECK_STRICT_GET_FILE_DESTINATION, L"Off", NULL, NULL, 0, NULL, true,
      IDS_AXTXT_LABEL_PLUGIN_BEHAVIOR }
};

/// <summary>
/// 文字コードの明示指定と自動判定の設定。
/// </summary>
const Field encodingFields[] = {
    { L"Encoding", IDS_AXTXT_LABEL_ENCODING, L"Auto", L"Auto|UTF-8|UTF-16LE|UTF-16BE|CP932|EUC-JP|CP51932|ISO-2022-JP|CP50221|CP50222" },
    { L"EncodingPriority", IDS_AXTXT_LABEL_ENCODING_PRIORITY, L"UTF-8,CP932,EUC-JP,ISO-2022-JP,UTF-16LE,UTF-16BE,CP50221,CP50222" }
};

/// <summary>
/// ページの大きさと本文領域に関する設定。
/// </summary>
const Field layoutFields[] = {
    { L"Width", IDS_AXTXT_LABEL_WIDTH, L"1080", NULL, &positivePixels },
    { L"Height", IDS_AXTXT_LABEL_HEIGHT, L"1440", NULL, &positivePixels },
    { L"MarginLeft", IDS_AXTXT_LABEL_MARGIN_LEFT, L"64", NULL, &nonnegativePixels },
    { L"MarginTop", IDS_AXTXT_LABEL_MARGIN_TOP, L"64", NULL, &nonnegativePixels },
    { L"MarginRight", IDS_AXTXT_LABEL_MARGIN_RIGHT, L"64", NULL, &nonnegativePixels },
    { L"MarginBottom", IDS_AXTXT_LABEL_MARGIN_BOTTOM, L"64", NULL, &nonnegativePixels }
};

/// <summary>
/// 本文タブでフォント、文字色、背景色、行間を編集する。
/// </summary>
const Field bodyFields[] = {
    { L"FontFamily", IDS_AXTXT_LABEL_FONT_FAMILY, L"Yu Gothic", NULL, NULL, IDS_AXTXT_PICK_FONT },
    { L"FontSize", IDS_AXTXT_LABEL_FONT_SIZE, L"24", NULL, &positivePixels },
    { L"FontWeight", IDS_AXTXT_LABEL_FONT_WEIGHT, L"400", NULL, &fontWeights },
    { L"TextColor", IDS_AXTXT_LABEL_TEXT_COLOR, L"#000000", NULL, NULL, IDS_AXTXT_PICK_COLOR },
    { L"BackgroundColor", IDS_AXTXT_LABEL_BACKGROUND_COLOR, L"#FFFFFF", NULL, NULL, IDS_AXTXT_PICK_COLOR },
    { L"LineSpacing", IDS_AXTXT_LABEL_LINE_SPACING, L"8", NULL, &nonnegativePixels },
    { L"AozoraRuby", IDS_AXTXT_LABEL_AOZORA_RUBY, L"Off", NULL, NULL, 0, NULL, true, IDS_AXTXT_LABEL_RUBY_SUPPORT },
    { L"RubySizePercent", IDS_AXTXT_LABEL_RUBY_SIZE, L"50", NULL, &rubyPercent },
    { L"WordWrapping", IDS_AXTXT_LABEL_WORD_WRAPPING, L"Standard", L"Standard|Character", NULL, 0, L"標準（既定）|文字単位" },
    { L"WritingDirection", IDS_AXTXT_LABEL_WRITING_DIRECTION, L"Horizontal", L"Horizontal|Vertical", NULL, 0, L"横書き|縦書き" },
    { L"TateChuYoko", IDS_AXTXT_CHECK_TATE_CHU_YOKO, L"On", NULL, NULL, 0, NULL, true, IDS_AXTXT_LABEL_TATE_CHU_YOKO, true },
    { L"DisableVpal", IDS_AXTXT_LABEL_DISABLE_VPAL, L"On", NULL, NULL, 0, NULL, true, IDS_AXTXT_LABEL_FONT_FEATURES, true },
    { L"DisableVkna", IDS_AXTXT_LABEL_DISABLE_VKNA, L"Off", NULL, NULL, 0, NULL, true, 0, true }
};

/// <summary>
/// 描画タブで DirectWrite の描画モードとアンチエイリアスの設定を編集する。
/// </summary>
const Field renderingFields[] = {
    { L"RenderingMode", IDS_AXTXT_LABEL_RENDERING_MODE, L"Default", L"Default|Natural|NaturalSymmetric|Aliased" },
    { L"EnhancedContrast", IDS_AXTXT_LABEL_ENHANCED_CONTRAST, L"Auto", NULL, &contrasts },
    { L"GrayscaleContrast", IDS_AXTXT_LABEL_GRAYSCALE_CONTRAST, L"1.5", NULL, &contrasts },
    { L"ClearTypeLevel", IDS_AXTXT_LABEL_CLEAR_TYPE_LEVEL, L"0", NULL, &clearTypeLevels },
    { L"Gamma", IDS_AXTXT_LABEL_GAMMA, L"Auto", NULL, &gammaValues }
};

/// <summary>
/// HTML の初期スタイルと上書きスタイルの設定。
/// </summary>
const Field htmlFields[] = {
    { L"HtmlDefaultStylesheet", IDS_AXTXT_LABEL_HTML_DEFAULT_CSS, L"", NULL, NULL, IDS_AXTXT_BROWSE_CSS },
    { L"HtmlOverrideStylesheet", IDS_AXTXT_LABEL_HTML_OVERRIDE_CSS, L"", NULL, NULL, IDS_AXTXT_BROWSE_CSS },
};

/// <summary>
/// ページ番号の位置、書式、文字サイズ、間隔の設定。
/// </summary>
const Field numberFields[] = {
    { L"PageNumberPosition", IDS_AXTXT_LABEL_NUMBER_POSITION, L"None", L"None|TopLeft|TopCenter|TopRight|BottomLeft|BottomCenter|BottomRight" },
    { L"PageNumberFormat", IDS_AXTXT_LABEL_NUMBER_FORMAT, L"{page} / {pages}" },
    { L"PageNumberFontSize", IDS_AXTXT_LABEL_NUMBER_SIZE, L"Auto", NULL, &positivePixels },
    { L"PageNumberMargin", IDS_AXTXT_LABEL_NUMBER_MARGIN, L"12", NULL, &nonnegativePixels }
};

/// <summary>
/// タブの並び。最後のタブで INI 全文を編集する。
/// </summary>
const Page pages[] = {
    { IDS_AXTXT_TAB_PLUGIN, pluginFields, _countof(pluginFields) },
    { IDS_AXTXT_TAB_ENCODING, encodingFields, _countof(encodingFields) },
    { IDS_AXTXT_TAB_PAGE, layoutFields, _countof(layoutFields) },
    { IDS_AXTXT_TAB_BODY, bodyFields, _countof(bodyFields) },
    { IDS_AXTXT_TAB_HTML, htmlFields, _countof(htmlFields) },
    { IDS_AXTXT_TAB_RENDERING, renderingFields, _countof(renderingFields) },
    { IDS_AXTXT_TAB_PAGE_NUMBER, numberFields, _countof(numberFields) },
    { IDS_AXTXT_TAB_INI_TEXT, NULL, 0 }
};

/// <summary>
/// INI テキストタブのインデックス。
/// </summary>
const int textPage = _countof(pages) - 1;

/// <summary>
/// INI の読み込みと保存で許容する最大バイト数。
/// </summary>
const int maxIniBytes = 32 * 1024 * 1024;

/// <summary>
/// 設定ダイアログを閉じるまで保持する編集状態。
/// </summary>
struct Editor {
    HINSTANCE module;
    std::wstring path;
    PluginSettings pluginSettings;
    bool missing;
    bool tabSupportsVisualStyles;
    std::unique_ptr<std::remove_pointer_t<HBRUSH>, decltype(&DeleteObject)> tabBackground { nullptr, DeleteObject };
    std::vector<char> original;
    std::wstring draft;
    std::wstring initialDraft;
    std::wstring pageDraft;
    int active;
    std::vector<HWND> controls;
    std::vector<HWND> inputs;
    std::vector<std::wstring> initialValues;
    std::wstring initialText;
    COLORREF customColors[16];
};

/// <summary>
/// Win32 エディットコントロールで編集できるよう改行を CRLF に揃える。
/// </summary>
/// <param name="text">表示する INI の本文。</param>
/// <returns>
/// CRLF に揃えた本文。
/// </returns>
std::wstring EditText(const std::wstring& text)
{
    std::wstring result;
    result.reserve(text.size());
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == L'\r' && i + 1 < text.size() && text[i + 1] == L'\n') ++i;
        if (text[i] == L'\r' || text[i] == L'\n') result += L"\r\n";
        else result += text[i];
    }
    return result;
}

/// <summary>
/// エディットまたはコンボボックスの入力文字列を取得する。
/// </summary>
/// <param name="control">入力コントロール。</param>
/// <returns>
/// 現在の入力文字列。
/// </returns>
std::wstring ControlText(HWND control)
{
    const int length = GetWindowTextLengthW(control);
    std::wstring text(static_cast<size_t>(length) + 1, L'\0');
    text.resize(GetWindowTextW(control, &text[0], length + 1));
    return text;
}

/// <summary>
/// INI と同じように、ピリオドを小数点として入力欄の数値を読む。
/// </summary>
/// <param name="text">数値を含む入力欄の文字列。</param>
/// <param name="value">変換した数値の格納先。</param>
/// <returns>
/// 入力全体が有効な数値なら true。
/// </returns>
bool ParseDisplayNumber(const std::wstring& text, double& value)
{
    _locale_t locale = _create_locale(LC_NUMERIC, "C");
    if (!locale) return false;
    wchar_t* end;
    value = _wcstod_l(text.c_str(), &end, locale);
    _free_locale(locale);
    if (end == text.c_str() || !_finite(value)) return false;
    while (*end == L' ' || *end == L'\t') ++end;
    return *end == L'\0';
}

/// <summary>
/// Auto や空欄から数値を増減するときの起点を取得する。
/// </summary>
/// <param name="editor">編集途中の既定の文書設定。</param>
/// <param name="field">数値の対象項目。</param>
/// <returns>
/// 設定の既定値、本文のフォントサイズ、または DirectWrite の既定値。
/// </returns>
double SpinStartValue(const Editor& editor, const Field& field)
{
    double value;
    if (ParseDisplayNumber(field.fallback, value)) return value;

    if (field.label == IDS_AXTXT_LABEL_NUMBER_SIZE) {
        const std::vector<std::wstring> keys(1, L"FontSize");
        std::vector<std::wstring> values(1, L"24");
        ReadSpiIniValues(editor.pageDraft, false, keys, values);
        return ParseDisplayNumber(values[0], value) && value >= 1 && value <= 16384 ? value : 24;
    }

    Microsoft::WRL::ComPtr<IDWriteFactory> factory;
    Microsoft::WRL::ComPtr<IDWriteRenderingParams> parameters;
    if (SUCCEEDED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                     reinterpret_cast<IUnknown**>(factory.GetAddressOf()))) &&
        SUCCEEDED(factory->CreateRenderingParams(parameters.GetAddressOf()))) {
        return field.label == IDS_AXTXT_LABEL_GAMMA ? parameters->GetGamma() : parameters->GetEnhancedContrast();
    }
    return field.label == IDS_AXTXT_LABEL_GAMMA ? 2.2 : 1.0;
}

/// <summary>
/// 手入力された数値または Auto を起点に、範囲内でスピンボタンの増減を適用する。
/// </summary>
/// <param name="editor">表示中の入力欄と文書設定。</param>
/// <param name="field">増減する数値の設定項目。</param>
/// <param name="input">更新する入力欄。</param>
/// <param name="delta">上方向で正、下方向で負の増減回数。</param>
void SpinValue(const Editor& editor, const Field& field, HWND input, int delta)
{
    const SpinRange& range = *field.spin;
    double value;
    const bool numeric = ParseDisplayNumber(ControlText(input), value);
    if (!numeric) value = SpinStartValue(editor, field);
    if (numeric && (delta > 0 ? value >= range.maximum : value <= range.minimum)) return;
    const double adjusted = value + delta * range.step;
    const double result = adjusted < range.minimum ? range.minimum
        : adjusted > range.maximum ? range.maximum : adjusted;
    wchar_t buffer[80];
    _locale_t locale = _create_locale(LC_NUMERIC, "C");
    if (!locale) return;
    const int count = _swprintf_s_l(buffer, _countof(buffer), L"%.*f", locale, range.decimals, result);
    _free_locale(locale);
    if (count > 0) SetWindowTextW(input, buffer);
}

/// <summary>
/// Windows の色選択ダイアログで選んだ色を #RRGGBB で入力欄に反映する。
/// </summary>
/// <param name="dialog">色選択ダイアログの親。</param>
/// <param name="editor">同じ設定画面で共有するユーザー設定色の格納先。</param>
/// <param name="field">色を選ぶ設定項目。</param>
/// <param name="input">更新する入力欄。</param>
void PickColor(HWND dialog, Editor& editor, const Field& field, HWND input)
{
    DWORD rgb = 0;
    if (!ParseRgbColor(ControlText(input), rgb)) ParseRgbColor(field.fallback, rgb);
    CHOOSECOLORW picker = {};
    picker.lStructSize = sizeof(picker);
    picker.hwndOwner = dialog;
    picker.rgbResult = RGB((rgb >> 16) & 0xff, (rgb >> 8) & 0xff, rgb & 0xff);
    picker.lpCustColors = editor.customColors;
    picker.Flags = CC_RGBINIT | CC_FULLOPEN;
    if (!ChooseColorW(&picker)) return;

    wchar_t text[8];
    swprintf_s(text, L"#%02X%02X%02X", static_cast<unsigned int>(GetRValue(picker.rgbResult)),
               static_cast<unsigned int>(GetGValue(picker.rgbResult)),
               static_cast<unsigned int>(GetBValue(picker.rgbResult)));
    SetWindowTextW(input, text);
}

/// <summary>
/// カンマ区切りのフォント候補から、前後の空白を除いた1項目を取得する。
/// </summary>
/// <param name="text">候補全体の文字列。</param>
/// <param name="offset">現在の項目の開始位置。</param>
/// <param name="end">現在の項目を終えるカンマの位置、または npos。</param>
/// <returns>
/// 取り出した候補の文字列。
/// </returns>
std::wstring FontCandidate(const std::wstring& text, size_t offset, size_t end)
{
    const std::wstring item = text.substr(offset, end == std::wstring::npos ? end : end - offset);
    const size_t first = item.find_first_not_of(L" \t");
    return first == std::wstring::npos ? std::wstring()
        : item.substr(first, item.find_last_not_of(L" \t") - first + 1);
}

/// <summary>
/// フォントの名前を比較するときに、候補名を囲む引用符を外す。
/// </summary>
/// <param name="candidate">前後の空白を除いたフォント候補。</param>
/// <returns>
/// DirectWrite に渡すフォントファミリー名。
/// </returns>
std::wstring FamilyName(const std::wstring& candidate)
{
    return candidate.size() >= 2 && candidate.front() == L'"' && candidate.back() == L'"'
        ? candidate.substr(1, candidate.size() - 2) : candidate;
}

/// <summary>
/// Windows のフォント選択を開き、選んだフォントを先頭の候補にする。
/// </summary>
/// <param name="dialog">フォント選択ダイアログの親。</param>
/// <param name="families">フォント候補の入力欄。</param>
/// <param name="fontSize">本文のフォントサイズの入力欄。</param>
/// <param name="fontWeight">本文のフォントの太さの入力欄。</param>
void PickFont(HWND dialog, HWND families, HWND fontSize, HWND fontWeight)
{
    const std::wstring original = ControlText(families);
    const std::wstring first = FamilyName(FontCandidate(original, 0, original.find(L',')));
    double size;
    if (!ParseDisplayNumber(ControlText(fontSize), size) || size < 1 || size > 16384) size = 24;
    double weight;
    if (!ParseDisplayNumber(ControlText(fontWeight), weight) || weight < 1 || weight > 999) weight = 400;

    HDC dc = GetDC(dialog);
    const int dpi = dc ? GetDeviceCaps(dc, LOGPIXELSY) : 96;
    if (dc) ReleaseDC(dialog, dc);
    LOGFONTW font = {};
    font.lfHeight = -MulDiv(static_cast<int>(size), dpi, 96);
    font.lfWeight = static_cast<LONG>(weight);
    font.lfCharSet = DEFAULT_CHARSET;
    wcsncpy_s(font.lfFaceName, first.c_str(), _TRUNCATE);

    CHOOSEFONTW picker = {};
    picker.lStructSize = sizeof(picker);
    picker.hwndOwner = dialog;
    picker.lpLogFont = &font;
    picker.Flags = CF_INITTOLOGFONTSTRUCT | CF_FORCEFONTEXIST | CF_NOVERTFONTS;
    if (!ChooseFontW(&picker)) return;

    const std::wstring chosen(font.lfFaceName);
    if (chosen.empty() || chosen.find(L',') != std::wstring::npos) return;
    std::wstring preferred = chosen;
    for (size_t offset = 0; offset < original.size();) {
        const size_t end = original.find(L',', offset);
        const std::wstring candidate = FontCandidate(original, offset, end);
        if (!candidate.empty() && !Equal(FamilyName(candidate), chosen)) preferred += L", " + candidate;
        if (end == std::wstring::npos) break;
        offset = end + 1;
    }

    // フォントダイアログは 1/10 ポイント。AXTXT のページ画像は 96 DPI で組版する。
    const int pixels = MulDiv(picker.iPointSize, 96, 720);
    if (pixels >= 1 && pixels <= 16384) SetWindowTextW(fontSize, std::to_wstring(pixels).c_str());
    if (font.lfWeight >= 1 && font.lfWeight <= 999) SetWindowTextW(fontWeight, std::to_wstring(font.lfWeight).c_str());
    SetWindowTextW(families, preferred.c_str());
}

/// <summary>
/// タブの位置に、ダイアログと同じフォントのコントロールを追加する。
/// </summary>
/// <param name="dialog">設定ダイアログ。</param>
/// <param name="editor">開いている設定の編集状態。</param>
/// <param name="windowClass">Win32 のウィンドウクラス。</param>
/// <param name="text">作成時に表示する文字列。</param>
/// <param name="style">コントロールのスタイル。</param>
/// <param name="edge">入力欄にクライアント境界を付ける場合は true。</param>
/// <param name="bounds">ダイアログ単位での位置と大きさ。</param>
/// <param name="id">コントロール ID。</param>
/// <returns>
/// 作成したコントロールのハンドル。
/// </returns>
HWND AddControl(HWND dialog, Editor& editor, const wchar_t* windowClass, const wchar_t* text,
                DWORD style, bool edge, RECT bounds, int id)
{
    MapDialogRect(dialog, &bounds);
    HWND control = CreateWindowExW(edge ? WS_EX_CLIENTEDGE : 0, windowClass, text,
        WS_CHILD | WS_VISIBLE | style, bounds.left, bounds.top, bounds.right - bounds.left,
        bounds.bottom - bounds.top, dialog, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
        editor.module, NULL);
    if (!control) throw std::runtime_error("Cannot create settings control.");
    // タブを Z オーダーの末尾に置き、Tab キーでタブから先頭の入力欄に折り返す。
    const HWND previous = editor.controls.empty() ? HWND_TOP : editor.controls.back();
    SetWindowPos(control, previous, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    editor.controls.push_back(control);
    SendMessageW(control, WM_SETFONT, SendMessageW(dialog, WM_GETFONT, 0, 0), TRUE);
    return control;
}
/// <summary>
/// 区切り文字で連結された選択肢から、指定位置の値を取り出す。
/// </summary>
/// <param name="choices">縦線で区切った選択肢。</param>
/// <param name="index">0 始まりの選択位置。</param>
/// <returns>
/// 選択位置の値。範囲外の場合は空文字列。
/// </returns>
std::wstring ChoiceAt(const wchar_t* choices, LRESULT index)
{
    const wchar_t* start = choices;
    for (LRESULT i = 0; i < index && start; ++i) {
        start = std::wcschr(start, L'|');
        if (start) ++start;
    }
    if (!start || index < 0) return std::wstring();
    const wchar_t* end = std::wcschr(start, L'|');
    return end ? std::wstring(start, end) : std::wstring(start);
}

/// <summary>
/// ルビの有効・無効に合わせて、サイズ欄と上下ボタンの編集可否を切り替える。
/// </summary>
/// <param name="dialog">設定ダイアログ。</param>
/// <param name="editor">現在のタブと入力欄を保持する編集状態。</param>
void UpdateRubySizeControls(HWND dialog, const Editor& editor)
{
    const Page& page = pages[editor.active];
    for (size_t i = 0; i + 1 < page.count; ++i) {
        if (page.fields[i].label != IDS_AXTXT_LABEL_AOZORA_RUBY) continue;
        const BOOL enabled = SendMessageW(editor.inputs[i], BM_GETCHECK, 0, 0) == BST_CHECKED;
        EnableWindow(editor.inputs[i + 1], enabled);
        EnableWindow(GetDlgItem(dialog, IDC_AXTXT_SPIN_FIRST + static_cast<int>(i + 1)), enabled);
        return;
    }
}

/// <summary>
/// 書字方向に合わせて、縦書き専用欄の編集可否を切り替える。チェックの状態は保持する。
/// </summary>
/// <param name="editor">現在のタブと入力欄を保持する編集状態。</param>
void UpdateVerticalControls(const Editor& editor)
{
    const Page& page = pages[editor.active];
    BOOL vertical = FALSE;
    for (size_t i = 0; i < page.count; ++i) {
        const Field& field = page.fields[i];
        if (field.label != IDS_AXTXT_LABEL_WRITING_DIRECTION) continue;
        const LRESULT selected = SendMessageW(editor.inputs[i], CB_GETCURSEL, 0, 0);
        vertical = Equal(ChoiceAt(field.choices, selected), L"Vertical");
        break;
    }
    for (size_t i = 0; i < page.count; ++i) {
        if (page.fields[i].verticalOnly)
            EnableWindow(editor.inputs[i], vertical);
    }
}

/// <summary>
/// 開いた CSS ファイルを INI のフォルダーからの相対パスに変換する。
/// </summary>
std::wstring StylesheetRelativeName(const std::wstring& iniPath, const std::wstring& selected)
{
    const auto base = std::filesystem::path(iniPath).parent_path();
    const std::filesystem::path file(selected);
    if (!base.is_absolute() || !file.is_absolute() ||
        !Equal(base.root_name().native(), file.root_name().native())) return {};
    const auto folders = base.relative_path();
    const auto components = file.relative_path();
    auto from = folders.begin();
    auto to = components.begin();
    while (from != folders.end() && to != components.end() && Equal(from->native(), to->native())) {
        ++from;
        ++to;
    }

    std::filesystem::path relative;
    for (; from != folders.end(); ++from) relative /= L"..";
    for (; to != components.end(); ++to) relative /= *to;
    if (relative.empty() || !Equal(FullPath((base / relative).native()), FullPath(selected))) return {};

    // INI は値の先頭の空白を取り除くため、必要なら現在のフォルダーを明示する。
    std::wstring encoded = relative.native().front() == L' ' ? L".\\" : L"";
    for (wchar_t c : relative.native()) {
        if (c == L'%') encoded += L"%25";
        else if (c == L'/') encoded += L'\\';
        else encoded += c;
    }
    return ResourceRelativePath(encoded).empty() ? std::wstring() : encoded;
}

/// <summary>
/// CSS を選択し、選択先が相対パスで指定できるときに編集欄へ入力する。
/// </summary>
void PickStylesheet(HWND owner, const Editor& editor, HWND input)
{
    const auto directory = std::filesystem::path(editor.path).parent_path();
    const std::wstring title = LoadSpiString(editor.module, IDS_AXTXT_PICK_CSS_TITLE);
    std::vector<wchar_t> path(32768);
    OPENFILENAMEW options = {};
    options.lStructSize = sizeof(options);
    options.hwndOwner = owner;
    options.lpstrFilter = L"CSS (*.css)\0*.css\0";
    options.lpstrFile = path.data();
    options.nMaxFile = static_cast<DWORD>(path.size());
    options.lpstrInitialDir = directory.c_str();
    options.lpstrTitle = title.c_str();
    options.Flags = OFN_EXPLORER | OFN_NOCHANGEDIR | OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    if (!GetOpenFileNameW(&options)) return;

    const std::wstring relative = StylesheetRelativeName(editor.path, path.data());
    if (relative.empty()) {
        ShowSettingsMessage(owner, editor.module, IDS_AXTXT_CSS_RELATIVE_ERROR, MB_ICONWARNING);
        return;
    }
    SetWindowTextW(input, relative.c_str());
}

/// <summary>
/// タブに応じた編集欄と説明を表示する。
/// </summary>
/// <param name="dialog">設定ダイアログ。</param>
/// <param name="editor">表示する設定の編集状態。</param>
/// <param name="index">表示するタブのインデックス。</param>
void ShowPage(HWND dialog, Editor& editor, int index)
{
    // スピンボタンを、関連付けた入力欄より先に破棄する。
    for (size_t i = editor.controls.size(); i > 0; --i) DestroyWindow(editor.controls[i - 1]);
    editor.controls.clear();
    editor.inputs.clear();
    editor.initialValues.clear();
    editor.active = index;
    editor.pageDraft = editor.draft;

    const Page& page = pages[index];
    if (!page.fields) {
        editor.initialText = EditText(editor.draft);
        const RECT bounds = { 15, 51, 379, 279 };
        HWND control = AddControl(dialog, editor, L"EDIT", L"", WS_TABSTOP | WS_HSCROLL | WS_VSCROLL |
            ES_MULTILINE | ES_AUTOVSCROLL | ES_AUTOHSCROLL | ES_WANTRETURN, true, bounds, IDC_AXTXT_INI_TEXT);
        SendMessageW(control, EM_SETLIMITTEXT, maxIniBytes, 0);
        SetWindowTextW(control, editor.initialText.c_str());
        editor.inputs.push_back(control);
        SetDlgItemTextW(dialog, IDC_AXTXT_HINT, LoadSpiString(editor.module, IDS_AXTXT_HINT_TEXT).c_str());
        return;
    }

    std::vector<std::wstring> keys;
    for (size_t i = 0; i < page.count; ++i) {
        keys.push_back(page.fields[i].key);
        editor.initialValues.push_back(page.fields[i].fallback);
    }
    if (!ReadSpiIniValues(editor.draft, index == 0, keys, editor.initialValues)) {
        TabCtrl_SetCurSel(GetDlgItem(dialog, IDC_AXTXT_TABS), textPage);
        ShowPage(dialog, editor, textPage);
        SetDlgItemTextW(dialog, IDC_AXTXT_HINT, LoadSpiString(editor.module, IDS_AXTXT_HINT_FIX_SYNTAX).c_str());
        return;
    }

    // プラグインタブでは上限の長い見出しが入る幅を取る。
    const int inputLeft = index == 0 ? 160 : 129;
    const bool htmlPage = page.title == IDS_AXTXT_TAB_HTML;
    for (size_t i = 0; i < page.count; ++i) {
        const Field& field = page.fields[i];
        const int top = 50 + static_cast<int>(i) * (htmlPage ? 34 : 18) + (index == 0 && i >= 3 ? 18 : 0);
        const RECT label = { 15, top + 2, inputLeft - 1, top + 15 };
        const std::wstring labelText = LoadSpiString(editor.module, field.label);
        if (!field.checkBox || field.checkBoxCaption) {
            const std::wstring caption = field.checkBox
                ? LoadSpiString(editor.module, field.checkBoxCaption) : labelText;
            AddControl(dialog, editor, L"STATIC", caption.c_str(), SS_LEFT, false, label,
                       IDC_AXTXT_LABEL_FIRST + static_cast<int>(i));
        }
        const int inputRight = field.picker ? 307 : 379;
        const RECT bounds = { inputLeft, top, field.unit ? inputLeft + 64 : inputRight,
                              top + (field.choices ? 105 : 14) };
        const int id = IDC_AXTXT_FIELD_FIRST + static_cast<int>(i);
        if (field.checkBox) {
            HWND input = AddControl(dialog, editor, L"BUTTON", labelText.c_str(),
                WS_TABSTOP | BS_AUTOCHECKBOX, false, bounds, id);
            SendMessageW(input, BM_SETCHECK, Equal(editor.initialValues[i], L"On") ? BST_CHECKED : BST_UNCHECKED, 0);
            editor.inputs.push_back(input);
            continue;
        }
        HWND input;
        if (field.choices) {
            input = AddControl(dialog, editor, L"COMBOBOX", L"", WS_TABSTOP | WS_VSCROLL |
                (field.displayChoices ? CBS_DROPDOWNLIST : CBS_DROPDOWN | CBS_AUTOHSCROLL), false, bounds, id);
            const wchar_t* option = field.displayChoices ? field.displayChoices : field.choices;
            LRESULT selection = CB_ERR;
            LRESULT choiceIndex = 0;
            while (*option) {
                const wchar_t* end = wcschr(option, L'|');
                const std::wstring choice = end ? std::wstring(option, end) : std::wstring(option);
                SendMessageW(input, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(choice.c_str()));
                if (field.displayChoices && Equal(editor.initialValues[i], ChoiceAt(field.choices, choiceIndex)))
                    selection = choiceIndex;
                ++choiceIndex;
                if (!end) break;
                option = end + 1;
            }
            if (field.displayChoices) SendMessageW(input, CB_SETCURSEL, static_cast<WPARAM>(selection), 0);
        } else {
            const DWORD style = WS_TABSTOP | ES_AUTOHSCROLL | (field.unit ? ES_NUMBER : 0);
            input = AddControl(dialog, editor, L"EDIT", L"", style, true, bounds, id);
            SendMessageW(input, EM_SETLIMITTEXT, maxIniBytes, 0);
        }
        if (!field.displayChoices) SetWindowTextW(input, editor.initialValues[i].c_str());
        editor.inputs.push_back(input);
        if (field.unit) {
            const RECT unit = { bounds.right + 5, label.top, bounds.right + 46, label.bottom };
            const std::wstring caption = LoadSpiString(editor.module, field.unit);
            AddControl(dialog, editor, L"STATIC", caption.c_str(), SS_LEFT, false, unit,
                       IDC_AXTXT_UNIT_FIRST + static_cast<int>(i));
        }
        if (field.spin) {
            const RECT arrows = { 366, top, 379, top + 14 };
            HWND spin = AddControl(dialog, editor, UPDOWN_CLASSW, L"", UDS_ALIGNRIGHT | UDS_ARROWKEYS,
                                   false, arrows, IDC_AXTXT_SPIN_FIRST + static_cast<int>(i));
            SendMessageW(spin, UDM_SETBUDDY, reinterpret_cast<WPARAM>(input), 0);
            SendMessageW(spin, UDM_SETRANGE32, static_cast<WPARAM>(-10000), 10000);
            SendMessageW(spin, UDM_SETPOS32, 0, 0);
        } else if (field.picker) {
            const RECT button = { 311, top, 379, top + 14 };
            const std::wstring title = LoadSpiString(editor.module, field.picker);
            AddControl(dialog, editor, L"BUTTON", title.c_str(), WS_TABSTOP | BS_PUSHBUTTON, false,
                       button, IDC_AXTXT_PICK_FIRST + static_cast<int>(i));
        }
        if (htmlPage) {
            const RECT noteBounds = { inputLeft, top + 17, 379, top + 30 };
            const UINT note = i == 0 ? IDS_AXTXT_NOTE_HTML_DEFAULT_CSS : IDS_AXTXT_NOTE_HTML_OVERRIDE_CSS;
            const std::wstring caption = LoadSpiString(editor.module, note);
            AddControl(dialog, editor, L"STATIC", caption.c_str(), SS_LEFT, false, noteBounds,
                       IDC_AXTXT_HTML_NOTE_FIRST + static_cast<int>(i));
        }
    }
    UpdateRubySizeControls(dialog, editor);
    UpdateVerticalControls(editor);
    if (index == 0) {
        const RECT bounds = { 15, 105, 379, 119 };
        const std::wstring hint = LoadSpiString(editor.module, IDS_AXTXT_HINT_EXTENSIONS);
        AddControl(dialog, editor, L"STATIC", hint.c_str(), SS_LEFT, false, bounds, IDC_AXTXT_EXTENSION_HINT);
    } else if (htmlPage) {
        const RECT bounds = { inputLeft, 121, 379, 147 };
        const std::wstring hint = LoadSpiString(editor.module, IDS_AXTXT_HINT_HTML);
        AddControl(dialog, editor, L"STATIC", hint.c_str(), SS_LEFT, false, bounds, IDC_AXTXT_HTML_HINT);
    }
    const UINT hint = index == 0 ? IDS_AXTXT_HINT_PLUGIN : IDS_AXTXT_HINT_DOCUMENT;
    SetDlgItemTextW(dialog, IDC_AXTXT_HINT, LoadSpiString(editor.module, hint).c_str());
}

/// <summary>
/// 表示中のタブで変更された入力を、保存前の編集状態へ取り込む。
/// </summary>
/// <param name="editor">編集する INI とフォームの状態。</param>
void CapturePage(Editor& editor)
{
    if (editor.active == textPage) {
        std::wstring text = ControlText(editor.inputs[0]);
        if (text != editor.initialText) editor.draft.swap(text);
        else editor.draft = editor.pageDraft;
        return;
    }

    const Page& page = pages[editor.active];
    std::wstring draft = editor.pageDraft;
    for (size_t i = 0; i < page.count; ++i) {
        const Field& field = page.fields[i];
        std::wstring value;
        if (field.checkBox) {
            const bool checked = SendMessageW(editor.inputs[i], BM_GETCHECK, 0, 0) == BST_CHECKED;
            if (checked == Equal(editor.initialValues[i], L"On")) continue;
            value = checked ? L"On" : L"Off";
        } else if (field.displayChoices) {
            const LRESULT selected = SendMessageW(editor.inputs[i], CB_GETCURSEL, 0, 0);
            if (selected == CB_ERR) continue; // INI テキスト上の不正値は検証時に報告する。
            value = ChoiceAt(field.choices, selected);
            if (Equal(value, editor.initialValues[i])) continue;
        } else {
            value = ControlText(editor.inputs[i]);
        }
        if (value != editor.initialValues[i] &&
            !UpdateSpiIniValue(draft, editor.active == 0, page.fields[i].key, value))
            throw std::runtime_error("Cannot update INI.");
    }
    editor.draft.swap(draft);
}

/// <summary>
/// 編集した INI を UTF-8 化し、元と同じフォルダーの一時ファイルから置き換える。
/// </summary>
/// <param name="dialog">エラーの表示先。</param>
/// <param name="editor">保存先、初回読み込み時のバイト列、編集後の本文。</param>
/// <returns>
/// ディスクへの保存に成功した場合は true。
/// </returns>
bool SaveDraft(HWND dialog, const Editor& editor)
{
    const int count = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS,
        editor.draft.c_str(), -1, NULL, 0, NULL, NULL);
    const size_t bomSize = editor.original.size() >= 3 && static_cast<BYTE>(editor.original[0]) == 0xef &&
        static_cast<BYTE>(editor.original[1]) == 0xbb && static_cast<BYTE>(editor.original[2]) == 0xbf ? 3 : 0;
    if (count <= 0 || static_cast<size_t>(count) - 1 + bomSize > maxIniBytes) {
        ShowSettingsMessage(dialog, editor.module, IDS_AXTXT_INI_LIMIT, MB_ICONWARNING);
        return false;
    }

    std::vector<char> bytes(static_cast<size_t>(count) + bomSize);
    if (bomSize) memcpy(bytes.data(), "\xef\xbb\xbf", bomSize);
    const int encoded = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, editor.draft.c_str(),
        -1, bytes.data() + bomSize, count, NULL, NULL);
    bytes.pop_back();
    std::wstring decoded;
    if (!encoded || !DecodeUtf8(bytes, decoded) || decoded != editor.draft) {
        ShowSettingsMessage(dialog, editor.module, IDS_AXTXT_INI_CHARACTERS, MB_ICONWARNING);
        return false;
    }

    // 開いている間に別のエディターで変更された場合は、元のファイルを上書きしない。
    std::vector<char> current;
    bool missing = false;
    const Result status = ReadBytes(editor.path, current, missing);
    if ((status != Success && !missing) || missing != editor.missing || current != editor.original) {
        ShowSettingsMessage(dialog, editor.module, IDS_AXTXT_INI_CHANGED, MB_ICONWARNING);
        return false;
    }

    if (WriteBytesAtomically(editor.path, bytes.data(), static_cast<DWORD>(bytes.size()), !editor.missing))
        return true;
    ShowSettingsMessage(dialog, editor.module, IDS_AXTXT_INI_WRITE_ERROR, MB_ICONERROR);
    return false;
}

/// <summary>
/// 現在のタブを取り込み、保存とプレビューで共通の設定エラーを表示する。
/// </summary>
bool ValidateDraft(HWND dialog, Editor& editor, PluginSettings& pluginSettings,
                   Settings* settings = NULL)
{
    CapturePage(editor);
    SpiIniError error = {};
    if (ValidateSpiIni(editor.draft, pluginSettings, error, settings)) return true;
    switch (error.type) {
    case SpiIniErrorType::Syntax:
        ShowSettingsMessage(dialog, editor.module, IDS_AXTXT_INI_SYNTAX_ERROR, MB_ICONWARNING,
                            std::to_wstring(error.line));
        break;
    case SpiIniErrorType::PluginValue:
        ShowSettingsMessage(dialog, editor.module, IDS_AXTXT_INI_PLUGIN_VALUE, MB_ICONWARNING, error.key);
        break;
    case SpiIniErrorType::DuplicateExtension: {
        std::wstring detail = error.extension + L"（";
        bool first = true;
        for (const auto& field : pluginFields) {
            if (!Equal(field.key, error.key) && !Equal(field.key, error.conflictingKey)) continue;
            if (!first) detail += L"、";
            detail += LoadSpiString(editor.module, field.label);
            first = false;
        }
        detail += L"）";
        ShowSettingsMessage(dialog, editor.module, IDS_AXTXT_INI_DUPLICATE_EXTENSION, MB_ICONWARNING, detail);
        break;
    }
    case SpiIniErrorType::DocumentValue:
        ShowSettingsMessage(dialog, editor.module, IDS_AXTXT_INI_DOCUMENT_VALUE, MB_ICONWARNING, error.key);
        break;
    case SpiIniErrorType::PageDimensions:
        ShowSettingsMessage(dialog, editor.module, IDS_AXTXT_INI_PAGE_DIMENSIONS, MB_ICONWARNING);
        break;
    }
    return false;
}

/// <summary>
/// 現在の編集内容を検証して保存し、保存したプラグイン設定を返す。
/// </summary>
void Accept(HWND dialog, Editor& editor)
{
    PluginSettings pluginSettings;
    if (!ValidateDraft(dialog, editor, pluginSettings)) return;
    if ((!editor.missing && editor.draft == editor.initialDraft) || SaveDraft(dialog, editor)) {
        editor.pluginSettings = std::move(pluginSettings);
        EndDialog(dialog, Success);
    }
}

/// <summary>
/// 実際にタブを実装しているコモンコントロールが視覚スタイルに対応するかを調べる。
/// </summary>
bool TabSupportsVisualStyles(HWND tabs)
{
    const auto module = reinterpret_cast<HMODULE>(GetClassLongPtrW(tabs, GCLP_HMODULE));
    if (!module) return false;

    const auto getVersion = reinterpret_cast<DLLGETVERSIONPROC>(
        reinterpret_cast<void*>(GetProcAddress(module, "DllGetVersion")));
    DLLVERSIONINFO version = { sizeof(version) };
    return getVersion && SUCCEEDED(getVersion(&version)) && version.dwMajorVersion >= 6;
}

/// <summary>
/// タブの表示領域と同じ大きさの背景をブラシにする。
/// </summary>
HBRUSH CreateTabBackgroundBrush(HWND tabs, HDC dc, int width, int height)
{
    if (width <= 0 || height <= 0) return NULL;

    const HTHEME theme = OpenThemeData(tabs, L"TAB");
    if (!theme) return NULL;

    const HDC buffer = CreateCompatibleDC(dc);
    const HBITMAP bitmap = buffer ? CreateCompatibleBitmap(dc, width, height) : NULL;
    HBRUSH brush = NULL;
    if (bitmap) {
        const HGDIOBJ previous = SelectObject(buffer, bitmap);
        if (previous) {
            const RECT bounds = { 0, 0, width, height };
            FillRect(buffer, &bounds, GetSysColorBrush(COLOR_BTNFACE));
            if (SUCCEEDED(DrawThemeBackground(theme, buffer, TABP_BODY, 0, &bounds, NULL))) {
                brush = CreatePatternBrush(bitmap);
            }
            SelectObject(buffer, previous);
        }
        DeleteObject(bitmap);
    }
    if (buffer) DeleteDC(buffer);
    CloseThemeData(theme);
    return brush;
}

/// <summary>
/// タブの背景に位置を合わせたブラシを返し、文字の描画をコントロールに任せる。
/// </summary>
HBRUSH TabBackgroundBrush(HWND tabs, HWND control, HDC dc, Editor& editor)
{
    RECT pane = {};
    GetClientRect(tabs, &pane);
    TabCtrl_AdjustRect(tabs, FALSE, &pane);
    if (!editor.tabBackground) {
        editor.tabBackground.reset(CreateTabBackgroundBrush(tabs, dc, pane.right - pane.left, pane.bottom - pane.top));
        if (!editor.tabBackground) return NULL;
    }

    POINT origin = { pane.left, pane.top };
    MapWindowPoints(tabs, control, &origin, 1);
    LPtoDP(dc, &origin, 1);
    SetBrushOrgEx(dc, origin.x, origin.y, NULL);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, GetSysColor(IsWindowEnabled(control) ? COLOR_BTNTEXT : COLOR_GRAYTEXT));
    return editor.tabBackground.get();
}

/// <summary>
/// ダイアログ単位をピクセルに換算した後、ボタン列の両端と下端の余白をそろえる。
/// </summary>
void AlignSettingsFooter(HWND dialog)
{
    WINDOWINFO window = { sizeof(window) };
    RECT preview = {}, cancel = {};
    if (!GetWindowInfo(dialog, &window) ||
        !GetWindowRect(GetDlgItem(dialog, IDC_AXTXT_PREVIEW), &preview) ||
        !GetWindowRect(GetDlgItem(dialog, IDCANCEL), &cancel)) return;

    const RECT& client = window.rcClient;
    const int margin = preview.left - client.left;
    const int horizontalShift = client.right - cancel.right - margin;
    if (horizontalShift) {
        const int buttons[] = { IDOK, IDCANCEL };
        for (int id : buttons) {
            const HWND button = GetDlgItem(dialog, id);
            RECT bounds = {};
            if (GetWindowRect(button, &bounds))
                SetWindowPos(button, NULL, bounds.left - client.left + horizontalShift, bounds.top - client.top,
                             0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        }
    }

    const int addedHeight = margin - (client.bottom - preview.bottom);
    if (addedHeight) {
        const RECT& frame = window.rcWindow;
        SetWindowPos(dialog, NULL, frame.left, frame.top - addedHeight / 2, frame.right - frame.left,
                     frame.bottom - frame.top + addedHeight, SWP_NOZORDER | SWP_NOACTIVATE);
    }
}

/// <summary>
/// 設定ダイアログの初期化、タブ移動、保存とキャンセルを処理する。
/// </summary>
/// <param name="dialog">設定ダイアログ。</param>
/// <param name="message">受け取った Windows メッセージ。</param>
/// <param name="parameter">コマンド ID などを含むメッセージの第1引数。</param>
/// <param name="context">初期化時の編集状態または通知情報。</param>
/// <returns>
/// 処理したメッセージの場合は TRUE。
/// </returns>
INT_PTR CALLBACK SettingsDialog(HWND dialog, UINT message, WPARAM parameter, LPARAM context)
{
    try {
        if (message == WM_INITDIALOG) {
            Editor& editor = *reinterpret_cast<Editor*>(context);
            SetWindowLongPtrW(dialog, DWLP_USER, context);
            SetWindowTextW(dialog, LoadSpiString(editor.module, IDS_AXTXT_SETTINGS_TITLE).c_str());
            SetDlgItemTextW(dialog, IDC_AXTXT_INI_PATH, editor.path.c_str());
            HWND tabs = GetDlgItem(dialog, IDC_AXTXT_TABS);
            editor.tabSupportsVisualStyles = TabSupportsVisualStyles(tabs);
            for (int i = 0; i < static_cast<int>(_countof(pages)); ++i) {
                TCITEMW item = {};
                item.mask = TCIF_TEXT;
                std::wstring title = LoadSpiString(editor.module, pages[i].title);
                item.pszText = &title[0];
                SendMessageW(tabs, TCM_INSERTITEMW, i, reinterpret_cast<LPARAM>(&item));
            }
            AlignSettingsFooter(dialog);
            ShowPage(dialog, editor, 0);
            SetFocus(tabs);
            return FALSE;
        }
        Editor* editor = reinterpret_cast<Editor*>(GetWindowLongPtrW(dialog, DWLP_USER));
        if (!editor) return FALSE;
        const Page& page = pages[editor->active];
        if (message == WM_THEMECHANGED || message == WM_SYSCOLORCHANGE || message == WM_SIZE) {
            editor->tabBackground.reset();
        }
        // クラシック表示では Windows 標準のブラシを使う。
        if (editor->tabSupportsVisualStyles && (message == WM_CTLCOLORSTATIC || message == WM_CTLCOLORBTN)) {
            const HWND control = reinterpret_cast<HWND>(context);
            const int id = GetDlgCtrlID(control);
            const int field = id - IDC_AXTXT_FIELD_FIRST;
            const bool checkBox = field >= 0 && field < static_cast<int>(page.count) && page.fields[field].checkBox;
            const bool label = id >= IDC_AXTXT_LABEL_FIRST &&
                id < IDC_AXTXT_LABEL_FIRST + static_cast<int>(page.count);
            const bool unit = id >= IDC_AXTXT_UNIT_FIRST &&
                id < IDC_AXTXT_UNIT_FIRST + static_cast<int>(page.count);
            const bool htmlNote = page.title == IDS_AXTXT_TAB_HTML && (id == IDC_AXTXT_HTML_HINT ||
                (id >= IDC_AXTXT_HTML_NOTE_FIRST && id < IDC_AXTXT_HTML_NOTE_FIRST + static_cast<int>(page.count)));
            if (checkBox || label || unit || htmlNote || id == IDC_AXTXT_EXTENSION_HINT) {
                return reinterpret_cast<INT_PTR>(
                    TabBackgroundBrush(GetDlgItem(dialog, IDC_AXTXT_TABS), control, reinterpret_cast<HDC>(parameter), *editor));
            }
        }
        if (message == WM_NOTIFY && parameter == IDC_AXTXT_TABS &&
            reinterpret_cast<NMHDR*>(context)->code == TCN_SELCHANGE) {
            CapturePage(*editor);
            const int index = TabCtrl_GetCurSel(GetDlgItem(dialog, IDC_AXTXT_TABS));
            if (index >= 0 && index <= textPage) ShowPage(dialog, *editor, index);
            return TRUE;
        }
        if (message == WM_NOTIFY && reinterpret_cast<NMHDR*>(context)->code == UDN_DELTAPOS &&
            parameter >= IDC_AXTXT_SPIN_FIRST && parameter < IDC_AXTXT_SPIN_FIRST + page.count) {
            const size_t index = parameter - IDC_AXTXT_SPIN_FIRST;
            const int delta = reinterpret_cast<NMUPDOWN*>(context)->iDelta;
            if (page.fields[index].spin && delta) SpinValue(*editor, page.fields[index], editor->inputs[index], delta);
            // 位置は変更せず、増減は現在の入力文字列に対して処理する。
            SetWindowLongPtrW(dialog, DWLP_MSGRESULT, TRUE);
            return TRUE;
        }
        if (message == WM_COMMAND &&
            LOWORD(parameter) >= IDC_AXTXT_FIELD_FIRST && LOWORD(parameter) < IDC_AXTXT_FIELD_FIRST + page.count) {
            const UINT label = page.fields[LOWORD(parameter) - IDC_AXTXT_FIELD_FIRST].label;
            if (HIWORD(parameter) == BN_CLICKED && label == IDS_AXTXT_LABEL_AOZORA_RUBY) {
                UpdateRubySizeControls(dialog, *editor);
                return TRUE;
            }
            if (HIWORD(parameter) == CBN_SELCHANGE && label == IDS_AXTXT_LABEL_WRITING_DIRECTION) {
                UpdateVerticalControls(*editor);
                return TRUE;
            }
        }
        if (message == WM_COMMAND && HIWORD(parameter) == BN_CLICKED &&
            LOWORD(parameter) >= IDC_AXTXT_PICK_FIRST && LOWORD(parameter) < IDC_AXTXT_PICK_FIRST + page.count) {
            const size_t index = LOWORD(parameter) - IDC_AXTXT_PICK_FIRST;
            const Field& field = page.fields[index];
            if (field.picker == IDS_AXTXT_PICK_COLOR) PickColor(dialog, *editor, field, editor->inputs[index]);
            if (field.picker == IDS_AXTXT_BROWSE_CSS) PickStylesheet(dialog, *editor, editor->inputs[index]);
            if (field.picker == IDS_AXTXT_PICK_FONT) {
                // 本文タブの先頭3欄（フォント候補、サイズ、太さ）に選択結果を反映する。
                PickFont(dialog, editor->inputs[0], editor->inputs[1], editor->inputs[2]);
            }
            return TRUE;
        }
        if (message == WM_COMMAND && LOWORD(parameter) == IDC_AXTXT_PREVIEW) {
            PluginSettings pluginSettings;
            Settings settings;
            if (ValidateDraft(dialog, *editor, pluginSettings, &settings) &&
                ShowDocumentPreview(editor->module, dialog, settings) != Success) {
                ShowSettingsMessage(dialog, editor->module, IDS_AXTXT_PREVIEW_ERROR, MB_ICONERROR);
            }
            return TRUE;
        }
        if (message == WM_COMMAND && LOWORD(parameter) == IDOK) {
            Accept(dialog, *editor);
            return TRUE;
        }
        if (message == WM_CLOSE || (message == WM_COMMAND && LOWORD(parameter) == IDCANCEL)) {
            EndDialog(dialog, Cancelled);
            return TRUE;
        }
    } catch (const std::bad_alloc&) {
        EndDialog(dialog, OutOfMemory);
        return TRUE;
    } catch (...) {
        EndDialog(dialog, InternalError);
        return TRUE;
    }
    return FALSE;
}

}

Result EditSpiConfiguration(HINSTANCE module, HWND parent, const std::wstring& path,
                            PluginSettings& pluginSettings)
{
    if (path.empty()) return ReadError;
    Editor editor = {};
    editor.module = module;
    editor.path = path;
    const Result status = ReadBytes(path, editor.original, editor.missing);
    if (editor.missing) editor.draft = L"[Plugin]\r\n\r\n[Document]\r\n";
    else if (status != Success || !DecodeUtf8(editor.original, editor.draft)) {
        ShowSettingsMessage(parent, module, IDS_AXTXT_INI_READ_ERROR, MB_ICONERROR);
        return status != Success ? status : InvalidData;
    }
    editor.initialDraft = editor.draft;

    INITCOMMONCONTROLSEX controls = { sizeof(controls), ICC_TAB_CLASSES | ICC_UPDOWN_CLASS };
    if (!InitCommonControlsEx(&controls)) return InternalError;
    const INT_PTR result = DialogBoxParamW(module, MAKEINTRESOURCEW(IDD_AXTXT_SETTINGS), parent,
        SettingsDialog, reinterpret_cast<LPARAM>(&editor));
    if (result == Success) pluginSettings = std::move(editor.pluginSettings);
    return result == -1 ? InternalError : static_cast<Result>(result);
}

}
