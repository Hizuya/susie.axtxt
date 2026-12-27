#include "html.h"
#include "vendor/litehtml/include/litehtml.h"
#include "vendor/litehtml/include/litehtml/el_text.h"
#include "vendor/litehtml/include/litehtml/el_space.h"
#include "vendor/litehtml/include/litehtml/stylesheet.h"
#include <wrl/client.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <new>
#include <map>
#include <mutex>
#include <set>

namespace axtxt {
namespace {

using Microsoft::WRL::ComPtr;
using litehtml::pixel_t;
using litehtml::uint_ptr;

/// <summary>
/// 文書ごとに読み込む外部スタイルシートの合計バイト数の上限。
/// </summary>
constexpr DWORD kMaxStylesheetBytes = 4 * 1024 * 1024;
/// <summary>
/// 文書ごとに外部スタイルシートの読み込みを試みる回数の上限。
/// </summary>
constexpr size_t kMaxStylesheets = 128;
/// <summary>
/// 外部スタイルシートをたどる参照の深さの上限。
/// </summary>
constexpr unsigned kMaxImportDepth = 8;
/// <summary>
/// 1文書から生成できる HTML のページ数の上限。
/// </summary>
constexpr size_t kMaxHtmlPages = 10000;

/// <summary>
/// UTF-8 の文字列を Win32 と DirectWrite が使う UTF-16 に変換する。
/// </summary>
std::wstring Wide(const std::string& text)
{
    if (text.empty() || text.size() > INT_MAX) return {};
    const int length = static_cast<int>(text.size());
    const int size = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), length, nullptr, 0);
    if (!size) return {};
    std::wstring result(size, L'\0');
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), length, result.data(), size)) return {};
    return result;
}

/// <summary>
/// 文書の UTF-16 文字列を litehtml が使う UTF-8 に変換する。
/// </summary>
std::string EncodeUtf8(const std::wstring& text)
{
    if (text.empty() || text.size() > INT_MAX) return {};
    const int length = static_cast<int>(text.size());
    const int size = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), length, nullptr, 0, nullptr, nullptr);
    if (!size) return {};
    std::string result(size, '\0');
    if (!WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), length, result.data(), size, nullptr, nullptr))
        return {};
    return result;
}

/// <summary>
/// 画像や CSS への相対参照を、参照を書いたファイルの位置から解決する。
/// </summary>
std::wstring ResolveResource(const std::wstring& source, const std::string& reference)
{
    const std::wstring path = ResourceRelativePath(Wide(reference));
    if (path.empty()) return {};
    return FullPath(source.substr(0, source.find_last_of(L"\\/") + 1) + path);
}

/// <summary>
/// litehtml の座標と寸法から Direct2D の矩形を作る。
/// </summary>
D2D1_RECT_F Rect(const litehtml::position& pos)
{
    return D2D1::RectF(pos.x, pos.y, pos.right(), pos.bottom());
}

/// <summary>
/// litehtml の RGBA で Direct2D の色を作る。
/// </summary>
D2D1_COLOR_F Color(const litehtml::web_color& color)
{
    return D2D1::ColorF(color.red / 255.0f, color.green / 255.0f, color.blue / 255.0f, color.alpha / 255.0f);
}

/// <summary>
/// AXTXT の RGB 設定値を CSS の16進色に変換する。
/// </summary>
std::string CssColor(DWORD rgb)
{
    char value[8];
    sprintf_s(value, "#%06lX", rgb & 0xffffffUL);
    return value;
}

/// <summary>
/// litehtml で共有する DirectWrite 書式と装飾。
/// </summary>
struct HtmlFont {
    ComPtr<IDWriteTextFormat> format;
    int decoration = 0;
};

/// <summary>
/// @import の元ファイルと祖先を保持する。baseurl にはこの配列の識別子を渡す。
/// </summary>
struct StylesheetSource {
    std::wstring path;
    size_t parent;
    unsigned depth;
};

/// <summary>
/// 読み込み済みの追加 CSS と、相対参照に使う起点の識別子。
/// </summary>
struct ConfiguredStylesheet {
    std::string text, base;
};

/// <summary>
/// 初期 CSS のメディア条件を確定し、HTML 内の CSS を集めたあとに上書き CSS を登録する。
/// </summary>
class HtmlRoot final : public litehtml::html_tag {
public:
    /// <summary>
    /// 追加 CSS のある文書のルート要素を作る。
    /// </summary>
    HtmlRoot(const litehtml::document::ptr& document, bool hasDefaults, ConfiguredStylesheet overrides)
        : litehtml::html_tag(document), hasDefaults_(hasDefaults), overrides_(std::move(overrides)) {}

    /// <summary>
    /// litehtml が初期 CSS を適用する前に、そのメディア条件を印刷用のページ寸法で評価する。
    /// </summary>
    void apply_stylesheet(const litehtml::css& sheet) override
    {
        if (hasDefaults_) {
            hasDefaults_ = false;
            litehtml::media_features media;
            get_document()->container()->get_media_features(media);
            std::set<litehtml::media_query_list_list*> evaluated;
            for (const auto& selector : sheet.selectors()) {
                const auto query = selector->m_media_query;
                if (query && evaluated.insert(query.get()).second) query->apply_media_features(media);
            }
        }
        litehtml::html_tag::apply_stylesheet(sheet);
    }

    /// <summary>
    /// 文書自身のスタイルシートの後ろに、INI の上書き CSS を同じ著者 CSS として登録する。
    /// </summary>
    void parse_attributes() override
    {
        litehtml::html_tag::parse_attributes();
        if (!overrides_.base.empty())
            get_document()->add_stylesheet(overrides_.text.c_str(), overrides_.base.c_str(), "");
        overrides_ = {};
    }

private:
    bool hasDefaults_;
    ConfiguredStylesheet overrides_;
};

/// <summary>
/// 描画した文字または画像の上下端。ページ境界を移動できるか判断する。
/// </summary>
using HtmlSpan = std::pair<float, float>;

/// <summary>
/// ページ境界を置けない範囲を、重なりのない昇順の区間に整理する。
/// </summary>
std::vector<HtmlSpan> ProtectedRuns(std::vector<HtmlSpan>& spans)
{
    std::sort(spans.begin(), spans.end());
    std::vector<HtmlSpan> runs;
    for (const auto& span : spans) {
        if (!runs.empty() && span.first < runs.back().second)
            runs.back().second = (std::max)(runs.back().second, span.second);
        else
            runs.push_back(span);
    }
    return runs;
}

/// <summary>
/// ページに収まる保護範囲の途中で切れるときは、その範囲の開始位置を返す。
/// </summary>
float BreakBeforeRun(const std::vector<HtmlSpan>& runs, float boundary, float maxHeight)
{
    const auto next = std::lower_bound(runs.begin(), runs.end(), boundary,
        [](const HtmlSpan& span, float y) { return span.first < y; });
    if (next == runs.begin()) return boundary;
    const auto& previous = *std::prev(next);
    return previous.second > boundary && previous.second - previous.first <= maxHeight
        ? previous.first : boundary;
}

}

/// <summary>
/// litehtml の文書と外部リソースを保持し、コールバックを DirectWrite と Direct2D に接続する。
/// </summary>
class HtmlDocument final : public litehtml::document_container {
public:
    /// <summary>
    /// 文書設定、UTF-8 の本文、参照の起点となるファイル名を保持する。
    /// </summary>
    HtmlDocument(const Document& input, std::string source)
        : settings_(input.settings), source_(std::move(source)), stylesheets_{ { input.sourcePath, 0, 0 } }
    {
    }

    /// <summary>
    /// HTML を整形して、文字と画像の描画範囲から各ページの境界を決める。
    /// </summary>
    Result Paginate(const std::wstring& defaultFamily, float width, float height)
    {
        defaultFamily_ = defaultFamily;
        defaultFamilyUtf8_ = EncodeUtf8(defaultFamily);
        viewport_ = litehtml::position(0, 0, width, height);
        HRESULT hr = DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                        reinterpret_cast<IUnknown**>(factory_.GetAddressOf()));
        if (SUCCEEDED(hr)) hr = factory_->GetSystemFontCollection(fonts_.GetAddressOf());
        if (FAILED(hr)) return hr == E_OUTOFMEMORY ? OutOfMemory : InternalError;

        ReadConfiguredStylesheet(settings_.htmlDefaultStylesheet, defaultStylesheet_);
        ReadConfiguredStylesheet(settings_.htmlOverrideStylesheet, overrideStylesheet_);

        std::string css = std::string(litehtml::master_css) +
            "\nhtml { color: " + CssColor(settings_.textColor) +
            "; font-weight: " + std::to_string(settings_.fontWeight) +
            "; } body { margin: 0; } img[width], img[height] { flex-shrink: 0; }\n";
        if (!defaultStylesheet_.base.empty()) {
            // 別々に読み込むことで、追加 CSS の先頭の @import と参照元を保つ。
            builtinStyles_ = std::move(css);
            css = "@import 'axtxt:builtin'; @import 'axtxt:default';";
        }
        document_ = litehtml::document::createFromString(
            litehtml::estring(source_, litehtml::encoding::utf_8), this, css);
        std::string().swap(source_);
        if (!document_) return InvalidData;
        document_->render(width);
        if (FAILED(status_)) return status_ == E_OUTOFMEMORY ? OutOfMemory : InternalError;
        const float pageHeight = std::floor(height);
        float end = std::ceil(document_->height());
        if (pageHeight < 1 || !std::isfinite(end) ||
            end > pageHeight * static_cast<float>(kMaxHtmlPages)) return InvalidData;

        // 実際に描く文字の上下端を調べ、ページ境界で文字が欠けないようにする。
        const litehtml::position all(0, 0, width, end);
        document_->draw(0, 0, 0, &all);
        if (FAILED(status_)) return status_ == E_OUTOFMEMORY ? OutOfMemory : InternalError;
        const auto textRuns = ProtectedRuns(textSpans_);
        if (!textRuns.empty()) end = (std::max)(end, textRuns.back().second);
        for (const auto& span : textRuns) imageSpans_.push_back(span);
        const auto runs = ProtectedRuns(imageSpans_);
        std::vector<HtmlSpan>().swap(textSpans_);
        std::vector<HtmlSpan>().swap(imageSpans_);

        offsets_.push_back(0);
        for (float start = 0; start < end;) {
            const float limit = (std::min)(start + pageHeight, end);
            float stop = BreakBeforeRun(runs, limit, pageHeight);
            // 画像と文字を一緒に収められない場合は文字だけを保護する。
            if (stop <= start || stop == limit)
                stop = BreakBeforeRun(textRuns, limit, pageHeight);
            if (stop <= start) stop = limit;
            if (offsets_.size() > kMaxHtmlPages || stop <= start) return InvalidData;
            offsets_.push_back(stop);
            start = stop;
        }
        if (offsets_.size() == 1) offsets_.push_back(0);
        return Success;
    }

    /// <summary>
    /// 末尾の境界を除いた、組版済みのページ数を返す。
    /// </summary>
    size_t PageCount() const { return offsets_.size() - 1; }

    /// <summary>
    /// 本文領域へ対象ページを描画し、そのページで使った描画資源を解放する。
    /// </summary>
    HRESULT Draw(size_t page, ID2D1RenderTarget* target, float x, float y, float width, float height)
    {
        // litehtml の文書とコールバックの作業状態を同時に使用しない。
        const std::lock_guard<std::mutex> lock(mutex_);
        status_ = S_OK;
        const float from = offsets_[page];
        const float used = (std::min)(height, offsets_[page + 1] - from);
        if (used <= 0) return S_OK;
        const litehtml::position clip(x, y, width, used);
        target->PushAxisAlignedClip(Rect(clip), D2D1_ANTIALIAS_MODE_ALIASED);
        target_ = target;
        try {
            document_->draw(reinterpret_cast<uint_ptr>(target), x, y - from, &clip);
        } catch (const std::bad_alloc&) {
            status_ = E_OUTOFMEMORY;
        } catch (...) {
            status_ = E_FAIL;
        }
        target_ = nullptr;
        pageBitmaps_.clear();
        while (clipDepth_ > 0) del_clip(target);
        target->PopAxisAlignedClip();
        return status_;
    }

private:
    /// <summary>
    /// 指定された書体の DirectWrite 書式を作り、組版に使う寸法を litehtml に渡す。
    /// </summary>
    uint_ptr create_font(const litehtml::font_description& desc, const litehtml::document*,
                         litehtml::font_metrics* metrics) override
    {
        const std::wstring family = SelectFamily(desc.family);
        const float size = (std::clamp)(desc.size, 1.0f, 4096.0f);
        const auto weight = static_cast<DWRITE_FONT_WEIGHT>((std::clamp)(desc.weight, 1, 999));
        const DWRITE_FONT_STYLE style = desc.style == litehtml::font_style_normal
            ? DWRITE_FONT_STYLE_NORMAL : DWRITE_FONT_STYLE_ITALIC;
        auto font = std::make_unique<HtmlFont>();
        HRESULT hr = factory_->CreateTextFormat(family.c_str(), fonts_.Get(), weight, style,
            DWRITE_FONT_STRETCH_NORMAL, size, L"ja-JP", font->format.GetAddressOf());
        if (SUCCEEDED(hr)) hr = font->format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        if (FAILED(hr)) {
            status_ = hr;
            return 0;
        }
        font->decoration = desc.decoration_line;

        UINT32 index = 0;
        BOOL found = FALSE;
        DWRITE_FONT_METRICS fm = {};
        ComPtr<IDWriteFontFamily> chosen;
        ComPtr<IDWriteFont> face;
        if (SUCCEEDED(fonts_->FindFamilyName(family.c_str(), &index, &found)) && found &&
            SUCCEEDED(fonts_->GetFontFamily(index, chosen.GetAddressOf())) &&
            SUCCEEDED(chosen->GetFirstMatchingFont(weight, DWRITE_FONT_STRETCH_NORMAL, style, face.GetAddressOf())))
            face->GetMetrics(&fm);
        metrics->font_size = size;
        const float scale = fm.designUnitsPerEm ? size / fm.designUnitsPerEm : 0.0f;
        metrics->ascent = scale ? fm.ascent * scale : size * 0.8f;
        metrics->descent = scale ? fm.descent * scale : size * 0.2f;
        metrics->height = metrics->ascent + metrics->descent;
        metrics->x_height = fm.xHeight ? fm.xHeight * scale : size * 0.5f;
        metrics->ch_width = text_width("0", reinterpret_cast<uint_ptr>(font.get()));
        metrics->super_shift = size * 0.33f;
        metrics->sub_shift = size * 0.2f;
        return reinterpret_cast<uint_ptr>(font.release());
    }

    /// <summary>
    /// litehtml が使い終えた DirectWrite 書式と装飾設定を解放する。
    /// </summary>
    void delete_font(uint_ptr font) override { delete reinterpret_cast<HtmlFont*>(font); }

    /// <summary>
    /// 折り返しを行わない DirectWrite の組版結果を取得する。
    /// </summary>
    ComPtr<IDWriteTextLayout> TextLayout(const char* text, uint_ptr handle)
    {
        ComPtr<IDWriteTextLayout> layout;
        if (!handle) return layout;
        const auto& font = *reinterpret_cast<const HtmlFont*>(handle);
        const std::wstring wide = Wide(text);
        const UINT32 length = static_cast<UINT32>(wide.size());
        HRESULT hr = factory_->CreateTextLayout(wide.c_str(), length, font.format.Get(), 0, 0, layout.GetAddressOf());
        if (SUCCEEDED(hr) && (font.decoration & litehtml::text_decoration_line_underline))
            hr = layout->SetUnderline(TRUE, { 0, length });
        if (SUCCEEDED(hr) && (font.decoration & litehtml::text_decoration_line_line_through))
            hr = layout->SetStrikethrough(TRUE, { 0, length });
        if (FAILED(hr)) {
            status_ = hr;
            layout.Reset();
        }
        return layout;
    }

    /// <summary>
    /// 行内の文字と末尾の空白を含めて、表示幅を計測する。
    /// </summary>
    pixel_t text_width(const char* text, uint_ptr font) override
    {
        const auto layout = TextLayout(text, font);
        if (!layout) return 0;
        DWRITE_TEXT_METRICS metrics = {};
        const HRESULT hr = layout->GetMetrics(&metrics);
        if (FAILED(hr)) {
            status_ = hr;
            return 0;
        }
        return metrics.widthIncludingTrailingWhitespace;
    }

    /// <summary>
    /// 改ページ時は文字の可視範囲を記録し、抽出時は Direct2D へ描画する。
    /// </summary>
    void draw_text(uint_ptr hdc, const char* text, uint_ptr font, litehtml::web_color color,
                   const litehtml::position& pos) override
    {
        const auto layout = TextLayout(text, font);
        if (!layout) return;
        if (!hdc) {
            DWRITE_OVERHANG_METRICS ink = {};
            const HRESULT hr = layout->GetOverhangMetrics(&ink);
            if (FAILED(hr)) {
                status_ = hr;
                return;
            }
            // TextLayout の高さは 0。配置の上端から見た可視範囲に丸めの余裕を足す。
            const float top = pos.y - ink.top;
            const float bottom = pos.y + ink.bottom;
            if (bottom > top) RememberSpan(textSpans_, top - 1, bottom + 1);
            if (reinterpret_cast<const HtmlFont*>(font)->decoration)
                RememberSpan(textSpans_, pos.y, pos.bottom());
            return;
        }
        const auto brush = Brush(color);
        if (brush)
            target_->DrawTextLayout(D2D1::Point2F(pos.x, pos.y), layout.Get(), brush.Get(),
                                    D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
    }

    /// <summary>
    /// CSS のポイント指定を 96 DPI のピクセルに換算する。
    /// </summary>
    pixel_t pt_to_px(float pt) const override { return pt * (96.0f / 72.0f); }
    /// <summary>
    /// CSS の文字サイズ指定がない場合に使う AXTXT の文字サイズを返す。
    /// </summary>
    pixel_t get_default_font_size() const override { return static_cast<float>(settings_.fontSize); }
    /// <summary>
    /// AXTXT の既定書体名を litehtml に UTF-8 で返す。
    /// </summary>
    const char* get_default_font_name() const override { return defaultFamilyUtf8_.c_str(); }

    /// <summary>
    /// 画像または円・四角形でリストマーカーを描画する。
    /// </summary>
    void draw_list_marker(uint_ptr hdc, const litehtml::list_marker& marker) override
    {
        if (!hdc) return;
        if (!marker.image.empty()) {
            litehtml::background_layer layer;
            layer.border_box = layer.clip_box = layer.origin_box = marker.pos;
            layer.repeat = litehtml::background_repeat_no_repeat;
            draw_image(hdc, layer, marker.image, marker.baseurl ? marker.baseurl : "");
            return;
        }
        const auto brush = Brush(marker.color);
        if (!brush) return;
        const auto& p = marker.pos;
        if (marker.marker_type == litehtml::list_style_type_square) {
            target_->FillRectangle(Rect(p), brush.Get());
        } else {
            const auto dot = D2D1::Ellipse(D2D1::Point2F(p.x + p.width / 2, p.y + p.height / 2),
                                          p.width / 2, p.height / 2);
            if (marker.marker_type == litehtml::list_style_type_circle)
                target_->DrawEllipse(dot, brush.Get());
            else
                target_->FillEllipse(dot, brush.Get());
        }
    }

    /// <summary>
    /// 相対参照の画像を文書の組版中に読み込む。
    /// </summary>
    void load_image(const char* src, const char* baseurl, bool) override { Image(src, baseurl); }

    /// <summary>
    /// 組版に使う画像の元寸法を返す。
    /// </summary>
    void get_image_size(const char* src, const char* baseurl, litehtml::size& size) override
    {
        const auto image = Image(src, baseurl);
        size.width = image ? static_cast<float>(image->originalWidth) : 0;
        size.height = image ? static_cast<float>(image->originalHeight) : 0;
    }

    /// <summary>
    /// 画像の配置と繰り返し指定を描画先に反映する。
    /// </summary>
    void draw_image(uint_ptr hdc, const litehtml::background_layer& layer, const std::string& url,
                    const std::string& baseurl) override
    {
        const auto image = Image(url, baseurl.c_str());
        if (!image) return;
        const auto& p = layer.origin_box;
        if (!hdc) {
            if (layer.repeat == litehtml::background_repeat_no_repeat && p.height <= viewport_.height)
                RememberSpan(imageSpans_, p.y, p.bottom());
            return;
        }
        if (p.width <= 0 || p.height <= 0) return;

        auto& bitmap = pageBitmaps_[image.get()];
        if (!bitmap) {
            const auto properties = D2D1::BitmapProperties(
                D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96, 96);
            const HRESULT hr = target_->CreateBitmap(D2D1::SizeU(image->width, image->height),
                image->pixels.data(), image->width * 4, properties, bitmap.GetAddressOf());
            if (FAILED(hr)) {
                status_ = hr;
                return;
            }
        }
        target_->PushAxisAlignedClip(Rect(layer.clip_box), D2D1_ANTIALIAS_MODE_ALIASED);
        if (layer.repeat == litehtml::background_repeat_no_repeat) {
            target_->DrawBitmap(bitmap.Get(), Rect(p));
        } else {
            const bool repeatX = layer.repeat != litehtml::background_repeat_repeat_y;
            const bool repeatY = layer.repeat != litehtml::background_repeat_repeat_x;
            const auto properties = D2D1::BitmapBrushProperties(D2D1_EXTEND_MODE_WRAP, D2D1_EXTEND_MODE_WRAP);
            const auto transform = D2D1::Matrix3x2F::Scale(p.width / static_cast<float>(image->width), p.height / static_cast<float>(image->height)) *
                                   D2D1::Matrix3x2F::Translation(p.x, p.y);
            const auto brushProperties = D2D1::BrushProperties(1, transform);
            ComPtr<ID2D1BitmapBrush> brush;
            const HRESULT hr = target_->CreateBitmapBrush(bitmap.Get(), properties, brushProperties, brush.GetAddressOf());
            if (SUCCEEDED(hr)) {
                const auto clip = Rect(layer.clip_box);
                target_->FillRectangle(D2D1::RectF(repeatX ? clip.left : p.x, repeatY ? clip.top : p.y,
                    repeatX ? clip.right : p.right(), repeatY ? clip.bottom : p.bottom()), brush.Get());
            } else {
                status_ = hr;
            }
        }
        target_->PopAxisAlignedClip();
    }

    /// <summary>
    /// 背景の単色レイヤーを描画する。
    /// </summary>
    void draw_solid_fill(uint_ptr hdc, const litehtml::background_layer& layer,
                         const litehtml::web_color& color) override
    {
        if (!hdc) return;
        const auto brush = Brush(color);
        if (brush) target_->FillRectangle(Rect(layer.clip_box), brush.Get());
    }

    /// <summary>
    /// 線形グラデーション用のコールバック。初版では描画を行わない。
    /// </summary>
    void draw_linear_gradient(uint_ptr, const litehtml::background_layer&,
                              const litehtml::background_layer::linear_gradient&) override {}
    /// <summary>
    /// 放射状グラデーション用のコールバック。初版では描画を行わない。
    /// </summary>
    void draw_radial_gradient(uint_ptr, const litehtml::background_layer&,
                              const litehtml::background_layer::radial_gradient&) override {}
    /// <summary>
    /// 円錐グラデーション用のコールバック。初版では描画を行わない。
    /// </summary>
    void draw_conic_gradient(uint_ptr, const litehtml::background_layer&,
                             const litehtml::background_layer::conic_gradient&) override {}

    /// <summary>
    /// 罫線の太さと色を使い、四辺を実線として描画する。
    /// </summary>
    void draw_borders(uint_ptr hdc, const litehtml::borders& b, const litehtml::position& pos, bool) override
    {
        if (!hdc) return;
        const auto draw = [this](const litehtml::border& border, float x1, float y1, float x2, float y2) {
            if (border.width <= 0 || border.style <= litehtml::border_style_hidden) return;
            const auto brush = Brush(border.color);
            if (brush) target_->FillRectangle(D2D1::RectF(x1, y1, x2, y2), brush.Get());
        };
        draw(b.top, pos.x, pos.y, pos.right(), pos.y + b.top.width);
        draw(b.bottom, pos.x, pos.bottom() - b.bottom.width, pos.right(), pos.bottom());
        draw(b.left, pos.x, pos.y, pos.x + b.left.width, pos.bottom());
        draw(b.right, pos.right() - b.right.width, pos.y, pos.right(), pos.bottom());
    }

    /// <summary>
    /// HTML のタイトル変更通知を受ける。Susie のページ名はページ番号から作る。
    /// </summary>
    void set_caption(const char*) override {}
    /// <summary>
    /// base 要素の通知を受ける。参照の起点には参照を書いたファイルを使う。
    /// </summary>
    void set_base_url(const char*) override {}
    /// <summary>
    /// 未処理の link 要素の通知を受ける。スタイルシートは import_css で読み込む。
    /// </summary>
    void link(const std::shared_ptr<litehtml::document>&, const litehtml::element::ptr&) override {}
    /// <summary>
    /// リンクの操作通知を受ける。ページ画像ではリンクの操作を扱わない。
    /// </summary>
    void on_anchor_click(const char*, const litehtml::element::ptr&) override {}
    /// <summary>
    /// マウスイベントの通知を受ける。ページ画像では操作を扱わない。
    /// </summary>
    void on_mouse_event(const litehtml::element::ptr&, litehtml::mouse_event) override {}
    /// <summary>
    /// カーソルの変更通知を受ける。ビューアーのカーソルは変更しない。
    /// </summary>
    void set_cursor(const char*) override {}

    /// <summary>
    /// CSS の指定に応じて文字の大文字と小文字を変換する。
    /// </summary>
    void transform_text(litehtml::string& text, litehtml::text_transform transform) override
    {
        std::wstring wide = Wide(text);
        if (wide.empty()) return;
        if (transform == litehtml::text_transform_uppercase)
            CharUpperBuffW(wide.data(), static_cast<DWORD>(wide.size()));
        else if (transform == litehtml::text_transform_lowercase)
            CharLowerBuffW(wide.data(), static_cast<DWORD>(wide.size()));
        else if (transform == litehtml::text_transform_capitalize)
            CharUpperBuffW(wide.data(), 1);
        text = EncodeUtf8(wide);
    }

    /// <summary>
    /// ローカルの外部 CSS を読み、入れ子の相対参照に使う起点を登録する。
    /// </summary>
    void import_css(litehtml::string& text, const litehtml::string& url, litehtml::string& baseurl) override
    {
        // 初期 CSS の組み立て時にだけ、組み込み規則と INI の CSS を1回ずつ渡す。
        if (baseurl.empty() && url == "axtxt:builtin" && !builtinStyles_.empty()) {
            text.swap(builtinStyles_);
            baseurl = "0";
            return;
        }
        if (baseurl.empty() && url == "axtxt:default" && !defaultStylesheet_.base.empty()) {
            text.swap(defaultStylesheet_.text);
            baseurl.swap(defaultStylesheet_.base);
            return;
        }

        const size_t parent = BaseIndex(baseurl.c_str());
        const auto& from = stylesheets_[parent];
        if (from.depth >= kMaxImportDepth || cssRequests_ >= kMaxStylesheets || !cssBytesLeft_) return;
        const std::wstring path = ResolveResource(from.path, url);
        if (path.empty()) return;
        for (size_t current = parent; current; current = stylesheets_[current].parent)
            if (Equal(path, stylesheets_[current].path)) return;

        ConfiguredStylesheet sheet;
        if (LoadStylesheet(path, parent, from.depth + 1, sheet) != Success) return;
        text.swap(sheet.text);
        baseurl.swap(sheet.base);
    }

    /// <summary>
    /// INI で指定された CSS の読み込みを試みる。失敗した場合はこの CSS を適用せずに描画する。
    /// </summary>
    void ReadConfiguredStylesheet(const std::wstring& path, ConfiguredStylesheet& sheet)
    {
        if (!path.empty()) LoadStylesheet(path, 0, 0, sheet);
    }

    /// <summary>
    /// 外部 CSS を共有の上限内で読み、相対参照の起点を登録する。
    /// </summary>
    Result LoadStylesheet(const std::wstring& path, size_t parent, unsigned depth, ConfiguredStylesheet& sheet)
    {
        if (cssRequests_ >= kMaxStylesheets) return InvalidData;
        ++cssRequests_;
        std::vector<char> bytes;
        bool missing = false;
        const Result read = ReadBytes(path, bytes, missing, nullptr, cssBytesLeft_, true);
        cssBytesLeft_ -= static_cast<DWORD>(bytes.size());
        if (read != Success) return read;
        std::wstring wide;
        if (!DecodeUtf8(bytes, wide) || wide.find(L'\0') != std::wstring::npos) return InvalidData;
        sheet.text = EncodeUtf8(wide);
        sheet.base = std::to_string(stylesheets_.size());
        stylesheets_.push_back({ path, parent, depth });
        return Success;
    }

    /// <summary>
    /// 描画中は CSS のクリップ領域を Direct2D の矩形として追加する。
    /// </summary>
    void set_clip(const litehtml::position& pos, const litehtml::border_radiuses&) override
    {
        if (!target_) return;
        target_->PushAxisAlignedClip(Rect(pos), D2D1_ANTIALIAS_MODE_ALIASED);
        ++clipDepth_;
    }

    /// <summary>
    /// CSS のクリップ領域を一段外す。
    /// </summary>
    void del_clip() override
    {
        if (target_ && clipDepth_ > 0) del_clip(target_);
    }

    /// <summary>
    /// 指定の描画先からクリップを一段外し、その段数を更新する。
    /// </summary>
    void del_clip(ID2D1RenderTarget* target)
    {
        target->PopAxisAlignedClip();
        --clipDepth_;
    }

    /// <summary>
    /// 組版で使うページ本文領域の矩形を返す。
    /// </summary>
    void get_viewport(litehtml::position& viewport) const override { viewport = viewport_; }

    /// <summary>
    /// 参照画像が読み込めない場合に、代替テキストを持つ要素を作る。
    /// </summary>
    litehtml::element::ptr create_element(const char* tag, const litehtml::string_map& attrs,
                                          const std::shared_ptr<litehtml::document>& doc) override
    {
        if (std::strcmp(tag, "html") == 0 &&
            (!defaultStylesheet_.base.empty() || !overrideStylesheet_.base.empty()))
            return std::make_shared<HtmlRoot>(doc, !defaultStylesheet_.base.empty(), std::move(overrideStylesheet_));
        if (std::strcmp(tag, "img") != 0) return {};
        const auto source = attrs.find("src");
        if (source != attrs.end() && Image(source->second, nullptr)) return {};
        const auto alt = attrs.find("alt");
        if (alt == attrs.end() || alt->second.empty()) return {};
        auto fallback = std::make_shared<litehtml::html_tag>(doc);
        split_text(alt->second.c_str(),
            [&fallback, &doc](const char* word) {
                fallback->appendChild(std::make_shared<litehtml::el_text>(word, doc));
            },
            [&fallback, &doc](const char* space) {
                fallback->appendChild(std::make_shared<litehtml::el_space>(space, doc));
            });
        return fallback;
    }

    /// <summary>
    /// 印刷用 CSS の判定に使うページ寸法と解像度を返す。
    /// </summary>
    void get_media_features(litehtml::media_features& media) const override
    {
        media.type = litehtml::media_type_print;
        media.width = viewport_.width;
        media.height = viewport_.height;
        media.device_width = static_cast<float>(settings_.width);
        media.device_height = static_cast<float>(settings_.height);
        media.color = 8;
        media.resolution = 96;
    }

    /// <summary>
    /// litehtml に既定の言語と地域を渡す。
    /// </summary>
    void get_language(litehtml::string& language, litehtml::string& culture) const override
    {
        language = "ja";
        culture = "JP";
    }

    /// <summary>
    /// CSS の書体候補からインストール済みの書体を選ぶ。
    /// </summary>
    std::wstring SelectFamily(const std::string& names)
    {
        for (size_t start = 0; start < names.size();) {
            const size_t end = names.find(',', start);
            const std::string name = names.substr(start, end - start);
            const size_t first = name.find_first_not_of(" \t\"'");
            const size_t last = name.find_last_not_of(" \t\"'");
            if (first != std::string::npos) {
                std::wstring family = Wide(name.substr(first, last - first + 1));
                if (Equal(family, L"monospace")) family = L"Consolas";
                if (Equal(family, L"serif")) family = L"Times New Roman";
                if (Equal(family, L"sans-serif") || Equal(family, L"system-ui")) family = defaultFamily_;
                UINT32 index = 0;
                BOOL found = FALSE;
                if (SUCCEEDED(fonts_->FindFamilyName(family.c_str(), &index, &found)) && found) return family;
            }
            if (end == std::string::npos) break;
            start = end + 1;
        }
        return defaultFamily_;
    }

    /// <summary>
    /// スタイルシートの参照識別子から、起点ファイルの配列位置を取得する。
    /// </summary>
    size_t BaseIndex(const char* baseurl) const
    {
        if (!baseurl || !*baseurl) return 0;
        char* end = nullptr;
        const unsigned long index = std::strtoul(baseurl, &end, 10);
        return *end == '\0' && index < stylesheets_.size() ? index : 0;
    }

    /// <summary>
    /// 相対参照を解決し、読み込み結果を文書内で共有する。抽出時は保持済みの値を使う。
    /// </summary>
    std::shared_ptr<const MarkdownBitmap> Image(const std::string& url, const char* baseurl)
    {
        const auto key = std::make_pair(BaseIndex(baseurl), url);
        const auto seen = imageReferences_.find(key);
        if (seen != imageReferences_.end()) return seen->second;
        if (target_) return {};
        const std::wstring path = ResolveResource(stylesheets_[key.first].path, url);
        std::shared_ptr<const MarkdownBitmap> image;
        if (!path.empty()) {
            const auto found = images_.find(path);
            if (found != images_.end()) {
                image = found->second;
            } else {
                image = LoadMarkdownImage(path, settings_, imageBytesLeft_);
                if (image) imageBytesLeft_ -= image->pixels.size();
                images_.emplace(path, image);
            }
        }
        imageReferences_.emplace(key, image);
        return image;
    }

    /// <summary>
    /// 描画先に CSS の色を適用するブラシを作る。
    /// </summary>
    ComPtr<ID2D1SolidColorBrush> Brush(const litehtml::web_color& color)
    {
        ComPtr<ID2D1SolidColorBrush> brush;
        const HRESULT hr = target_->CreateSolidColorBrush(Color(color), brush.GetAddressOf());
        if (FAILED(hr)) status_ = hr;
        return brush;
    }

    /// <summary>
    /// 整数ピクセルで上下を囲んで、改ページで保護する範囲に追加する。
    /// </summary>
    void RememberSpan(std::vector<HtmlSpan>& spans, float top, float bottom)
    {
        if (bottom > top && std::isfinite(top) && std::isfinite(bottom))
            spans.emplace_back(std::floor(top), std::ceil(bottom));
    }

    const Settings settings_;
    std::string source_, builtinStyles_;
    ConfiguredStylesheet defaultStylesheet_, overrideStylesheet_;
    std::vector<StylesheetSource> stylesheets_;
    DWORD cssBytesLeft_ = kMaxStylesheetBytes;
    size_t cssRequests_ = 0;
    size_t imageBytesLeft_ = kDocumentImageBytes;
    std::map<std::wstring, std::shared_ptr<const MarkdownBitmap>> images_;
    std::map<std::pair<size_t, std::string>, std::shared_ptr<const MarkdownBitmap>> imageReferences_;
    std::map<const MarkdownBitmap*, ComPtr<ID2D1Bitmap>> pageBitmaps_;
    std::wstring defaultFamily_;
    std::string defaultFamilyUtf8_;
    litehtml::position viewport_;
    std::vector<HtmlSpan> textSpans_;
    std::vector<HtmlSpan> imageSpans_;
    std::vector<float> offsets_;
    HRESULT status_ = S_OK;
    ID2D1RenderTarget* target_ = nullptr;
    unsigned clipDepth_ = 0;
    ComPtr<IDWriteFactory> factory_;
    ComPtr<IDWriteFontCollection> fonts_;
    std::mutex mutex_;
    litehtml::document::ptr document_;
};

Result ReadHtml(Document& document, const std::vector<char>& bytes)
{
    std::string utf8;
    const Settings& settings = document.settings;
    if (settings.encoding == Auto) {
        // 暫定の符号化を置き、BOM と meta のどちらもない場合だけ AXTXT に判定させる。
        litehtml::estring source(std::string(bytes.begin(), bytes.end()), litehtml::encoding::replacement,
                                 litehtml::confidence::tentative);
        litehtml::encoding_sniffing_algorithm(source);
        if (source.encoding != litehtml::encoding::replacement)
            utf8 = litehtml::decode(source, source.encoding);
    }
    if (utf8.empty() && !bytes.empty()) {
        std::wstring text;
        if (!DecodeText(bytes, settings.encoding, settings.priority, text)) return InvalidData;
        utf8 = EncodeUtf8(text);
        if (utf8.empty() && !text.empty()) return InvalidData;
    }
    document.html = std::make_shared<HtmlDocument>(document, std::move(utf8));
    return Success;
}

Result PaginateHtml(Document& document, float width, float height)
{
    const Result result = document.html->Paginate(document.font, width, height);
    if (result != Success) return result;
    // 書庫 API が使うページ数と末尾要素だけを共有する。実際の描画境界は HtmlDocument が持つ。
    document.boundaries.resize(document.html->PageCount() + 1);
    return Success;
}

HRESULT DrawHtmlPage(const Document& document, size_t page, ID2D1RenderTarget* target,
                     float x, float y, float width, float height)
{
    return document.html->Draw(page, target, x, y, width, height);
}

}