#define ISOLATION_AWARE_ENABLED 1
#include "configuration.h"
#include "layout.h"
#include "resource.h"
#include <commctrl.h>
#include <shellapi.h>
#include <wrl/client.h>
#include <algorithm>
#include <cwchar>
#include <new>

// SysLink を、ホスト側でバージョン 6 を指定していない場合も使用する。
#pragma comment(linker, "/manifestdependency:\"type='win32' name='Microsoft.Windows.Common-Controls' " \
                        "version='6.0.0.0' processorArchitecture='x86' publicKeyToken='6595b64144ccf1df' language='*'\"")

namespace axtxt {
namespace {

using Microsoft::WRL::ComPtr;

/// <summary>
/// 倍率の選択肢。0 はページ全体表示を表し、原寸を上限とする。
/// </summary>
const int zoomLevels[] = { 0, 25, 50, 75, 100, 125, 150, 200, 300, 400 };

/// <summary>
/// プレビューを閉じても同じプロセス内で保持する表示状態。
/// </summary>
struct PreviewState {
    RECT bounds;
    size_t page;
    size_t zoomIndex;
};

/// <summary>
/// 最後に閉じたプレビューの状態。設定ダイアログの排他ロック内で読み書きする。
/// </summary>
PreviewState previousPreview = {};

/// <summary>
/// モーダルダイアログが開いている間の文書、表示中の画像と表示状態。
/// </summary>
struct Preview {
    Document document;
    ComPtr<IWICImagingFactory> wic;
    ComPtr<IWICBitmap> bitmap;
    std::vector<BYTE> pixels;
    std::wstring errorText;
    std::wstring fitText;
    std::wstring title;
    std::wstring sourceError;
    PreviewState state = {};
    int displayedTenths = -1;
    SIZE imageSize = {};
};

/// <summary>
/// 表示寸法、タイトルの倍率、スクロール範囲を更新して再描画を要求する。
/// </summary>
/// <param name="view">ページ表示領域のウィンドウ。</param>
/// <param name="preview">画像寸法と倍率を更新するプレビュー状態。</param>
/// <param name="resetScroll">表示位置をページの先頭に戻す場合は true。</param>
void UpdateView(HWND view, Preview& preview, bool resetScroll)
{
    RECT area = {};
    GetClientRect(view, &area);
    const Settings& settings = preview.document.settings;
    const int zoom = zoomLevels[preview.state.zoomIndex];
    int zoomTenths = zoom * 10;
    if (zoom) {
        preview.imageSize.cx = MulDiv(settings.width, zoom, 100);
        preview.imageSize.cy = MulDiv(settings.height, zoom, 100);
    } else {
        const int availableWidth = (std::max)(1L, area.right - 16);
        const int availableHeight = (std::max)(1L, area.bottom - 16);
        const double scale = (std::min)(1.0, (std::min)(static_cast<double>(availableWidth) / settings.width,
                                                       static_cast<double>(availableHeight) / settings.height));
        preview.imageSize.cx = static_cast<LONG>(settings.width * scale);
        preview.imageSize.cy = static_cast<LONG>(settings.height * scale);
        zoomTenths = static_cast<int>(scale * 1000 + 0.5);
    }
    preview.imageSize.cx = (std::max)(1L, preview.imageSize.cx);
    preview.imageSize.cy = (std::max)(1L, preview.imageSize.cy);
    if (zoomTenths != preview.displayedTenths) {
        preview.displayedTenths = zoomTenths;
        wchar_t caption[128] = {};
        if (zoomTenths % 10 == 0)
            swprintf_s(caption, L"%ls - %d%%", preview.title.c_str(), zoomTenths / 10);
        else
            swprintf_s(caption, L"%ls - %d.%d%%", preview.title.c_str(), zoomTenths / 10, zoomTenths % 10);
        SetWindowTextW(GetParent(view), caption);
    }

    // スクロールバーの領域を常に確保し、片方の出現で表示寸法が変わらないようにする。
    SCROLLINFO info = { sizeof(info), SIF_RANGE | SIF_PAGE | SIF_POS | SIF_DISABLENOSCROLL };
    info.nMax = preview.imageSize.cx - 1;
    info.nPage = static_cast<UINT>((std::max)(1L, area.right));
    info.nPos = resetScroll ? 0 : GetScrollPos(view, SB_HORZ);
    SetScrollInfo(view, SB_HORZ, &info, TRUE);
    info.nMax = preview.imageSize.cy - 1;
    info.nPage = static_cast<UINT>((std::max)(1L, area.bottom));
    info.nPos = resetScroll ? 0 : GetScrollPos(view, SB_VERT);
    SetScrollInfo(view, SB_VERT, &info, TRUE);
    InvalidateRect(view, NULL, FALSE);
}

/// <summary>
/// スクロールバーの操作に応じて表示位置を更新する。
/// </summary>
/// <param name="view">スクロール対象のページ表示領域。</param>
/// <param name="bar">水平または垂直のスクロールバー。</param>
/// <param name="command">行移動、ページ移動、つまみの位置などの通知コード。</param>
void ScrollView(HWND view, int bar, UINT command)
{
    SCROLLINFO info = { sizeof(info), SIF_ALL };
    if (!GetScrollInfo(view, bar, &info)) return;
    const int previous = info.nPos;
    switch (command) {
    case SB_LINEUP:        info.nPos -= 32; break;
    case SB_LINEDOWN:      info.nPos += 32; break;
    case SB_PAGEUP:        info.nPos -= static_cast<int>(info.nPage); break;
    case SB_PAGEDOWN:      info.nPos += static_cast<int>(info.nPage); break;
    case SB_THUMBTRACK:
    case SB_THUMBPOSITION: info.nPos = info.nTrackPos; break;
    case SB_TOP:           info.nPos = info.nMin; break;
    case SB_BOTTOM:        info.nPos = info.nMax; break;
    default:               return;
    }
    info.fMask = SIF_POS;
    if (SetScrollInfo(view, bar, &info, TRUE) != previous) InvalidateRect(view, NULL, FALSE);
}

/// <summary>
/// ページ画像を指定倍率に拡縮し、表示領域のうち再描画が必要な部分を転送する。
/// </summary>
/// <param name="view">ページ表示領域のウィンドウ。</param>
/// <param name="dc">再描画先のデバイスコンテキスト。</param>
/// <param name="client">画面に見えている表示領域。</param>
/// <param name="dirty">再描画が必要な範囲。</param>
/// <param name="preview">表示画像、倍率、拡縮バッファを保持する状態。</param>
/// <returns>
/// 描画に成功した場合や再描画が不要な場合は true。
/// </returns>
bool DrawVisiblePage(HWND view, HDC dc, const RECT& client, const RECT& dirty, Preview& preview)
{
    const SIZE size = preview.imageSize;
    const LONG x = (std::max)(0L, (client.right - size.cx) / 2);
    const LONG y = (std::max)(0L, (client.bottom - size.cy) / 2);
    const RECT image = { x, y, x + (std::min)(client.right, size.cx), y + (std::min)(client.bottom, size.cy) };
    // 画像の下を先に塗りつぶすと、スクロールのたびに背景色が見えることがある。
    const RECT margins[] = {
        { client.left, client.top, client.right, image.top },
        { client.left, image.bottom, client.right, client.bottom },
        { client.left, image.top, image.left, image.bottom },
        { image.right, image.top, client.right, image.bottom }
    };
    const HBRUSH background = GetSysColorBrush(COLOR_APPWORKSPACE);
    for (const RECT& margin : margins) {
        RECT update = {};
        if (IntersectRect(&update, &margin, &dirty)) FillRect(dc, &update, background);
    }

    RECT visibleArea = {};
    if (!IntersectRect(&visibleArea, &image, &dirty) || !RectVisible(dc, &visibleArea)) return true;
    const WICRect visible = { GetScrollPos(view, SB_HORZ) + visibleArea.left - x,
                              GetScrollPos(view, SB_VERT) + visibleArea.top - y,
                              visibleArea.right - visibleArea.left, visibleArea.bottom - visibleArea.top };

    IWICBitmapSource* source = preview.bitmap.Get();
    ComPtr<IWICBitmapScaler> scaler;
    const Settings& settings = preview.document.settings;
    if (size.cx != settings.width || size.cy != settings.height) {
        HRESULT status = preview.wic->CreateBitmapScaler(scaler.GetAddressOf());
        if (FAILED(status)) return false;
        const WICBitmapInterpolationMode mode = size.cx > settings.width || size.cy > settings.height
            ? WICBitmapInterpolationModeCubic : WICBitmapInterpolationModeFant;
        status = scaler->Initialize(source, static_cast<UINT>(size.cx), static_cast<UINT>(size.cy), mode);
        if (FAILED(status)) return false;
        source = scaler.Get();
    }

    WICPixelFormatGUID format = {};
    if (FAILED(source->GetPixelFormat(&format))) return false;
    ComPtr<IWICFormatConverter> converter;
    if (!IsEqualGUID(format, GUID_WICPixelFormat32bppBGR) &&
        !IsEqualGUID(format, GUID_WICPixelFormat32bppBGRA)) {
        // GDI に渡す色を、乗算済みアルファから通常の RGB 値に戻す。
        HRESULT status = preview.wic->CreateFormatConverter(converter.GetAddressOf());
        if (FAILED(status)) return false;
        status = converter->Initialize(source, GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone,
                                       NULL, 0, WICBitmapPaletteTypeCustom);
        if (FAILED(status)) return false;
        source = converter.Get();
    }

    // ズーム後も、画面内に入るピクセルだけを一時バッファに保持する。
    const UINT stride = static_cast<UINT>(visible.Width) * 4;
    const UINT rows = static_cast<UINT>(visible.Height);
    if (rows > preview.pixels.max_size() / stride) return false;
    const UINT bytes = stride * rows;
    preview.pixels.resize(bytes);
    if (FAILED(source->CopyPixels(&visible, stride, bytes, preview.pixels.data()))) return false;

    BITMAPINFO dib = {};
    dib.bmiHeader.biSize = sizeof(dib.bmiHeader);
    dib.bmiHeader.biWidth = visible.Width;
    dib.bmiHeader.biHeight = -visible.Height;
    dib.bmiHeader.biPlanes = 1;
    dib.bmiHeader.biBitCount = 32;
    dib.bmiHeader.biCompression = BI_RGB;
    return SetDIBitsToDevice(dc, visibleArea.left, visibleArea.top, static_cast<DWORD>(visible.Width),
                            static_cast<DWORD>(visible.Height),
                            0, 0, 0, static_cast<UINT>(visible.Height), preview.pixels.data(), &dib, DIB_RGB_COLORS) != 0;
}

/// <summary>
/// ページ表示領域の再描画、スクロール、リサイズを処理する。
/// </summary>
/// <param name="view">サブクラス化したページ表示領域。</param>
/// <param name="message">Windows メッセージ。</param>
/// <param name="parameter">メッセージの第1引数。</param>
/// <param name="context">メッセージの第2引数。</param>
/// <param name="id">サブクラスの ID。</param>
/// <param name="data">Preview のアドレス。</param>
/// <returns>
/// 処理したメッセージの結果、または既定のサブクラス処理の結果。
/// </returns>
LRESULT CALLBACK PreviewView(HWND view, UINT message, WPARAM parameter, LPARAM context,
                             UINT_PTR id, DWORD_PTR data)
{
    Preview& preview = *reinterpret_cast<Preview*>(data);
    switch (message) {
    case WM_NCHITTEST:
        // STATIC の透過ヒットテストを避け、非クライアント領域のスクロールバーも操作できるようにする。
        return DefWindowProcW(view, message, parameter, context);
    case WM_NCLBUTTONDOWN:
    case WM_NCLBUTTONDBLCLK:
        // STATIC がクリックを処理する前に、標準スクロールバーの操作を Windows に任せる。
        if (parameter == HTHSCROLL || parameter == HTVSCROLL)
            return DefWindowProcW(view, message, parameter, context);
        break;
    case WM_ERASEBKGND:
        return TRUE;
    case WM_PAINT: {
        PAINTSTRUCT paint = {};
        HDC dc = BeginPaint(view, &paint);
        RECT client = {};
        GetClientRect(view, &client);
        bool drawn = false;
        try {
            drawn = DrawVisiblePage(view, dc, client, paint.rcPaint, preview);
        } catch (const std::bad_alloc&) {
            // 描画領域が確保できない場合も、ウィンドウプロシージャの外に例外を出さない。
        }
        if (!drawn) {
            FillRect(dc, &paint.rcPaint, GetSysColorBrush(COLOR_WINDOW));
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, GetSysColor(COLOR_WINDOWTEXT));
            DrawTextW(dc, preview.errorText.c_str(), -1, &client, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
        EndPaint(view, &paint);
        return 0;
    }
    case WM_HSCROLL:
    case WM_VSCROLL:
        ScrollView(view, message == WM_HSCROLL ? SB_HORZ : SB_VERT, LOWORD(parameter));
        return 0;
    case WM_SIZE:
        UpdateView(view, preview, false);
        break;
    case WM_NCDESTROY:
        RemoveWindowSubclass(view, PreviewView, id);
        break;
    }
    return DefSubclassProc(view, message, parameter, context);
}

/// <summary>
/// 現在のページ番号と前後ボタンの有効状態を更新する。
/// </summary>
/// <param name="dialog">プレビューダイアログ。</param>
/// <param name="preview">改ページ結果と現在のページを持つ状態。</param>
void UpdatePageControls(HWND dialog, const Preview& preview)
{
    const size_t count = preview.document.boundaries.size() - 1;
    wchar_t label[32] = {};
    swprintf_s(label, L"%u / %u", static_cast<unsigned>(preview.state.page + 1), static_cast<unsigned>(count));
    SetDlgItemTextW(dialog, IDC_AXTXT_PREVIEW_PAGE, label);
    const HWND previous = GetDlgItem(dialog, IDC_AXTXT_PREVIEW_PREVIOUS);
    const HWND next = GetDlgItem(dialog, IDC_AXTXT_PREVIEW_NEXT);
    const HWND focus = GetFocus();
    EnableWindow(previous, preview.state.page > 0);
    EnableWindow(next, preview.state.page + 1 < count);
    if (focus == previous && preview.state.page == 0 && count > 1)
        SendMessageW(dialog, WM_NEXTDLGCTL, reinterpret_cast<WPARAM>(next), TRUE);
    if (focus == next && preview.state.page + 1 == count && count > 1)
        SendMessageW(dialog, WM_NEXTDLGCTL, reinterpret_cast<WPARAM>(previous), TRUE);
}

/// <summary>
/// プレビューの操作部を配置できるウィンドウの最小寸法を返す。
/// </summary>
/// <param name="dialog">寸法とウィンドウスタイルの取得元。</param>
/// <returns>
/// 枠を含む最小の幅と高さ。単位はピクセル。
/// </returns>
SIZE MinimumPreviewSize(HWND dialog)
{
    RECT minimum = { 0, 0, 382, 180 };
    MapDialogRect(dialog, &minimum);
    AdjustWindowRectEx(&minimum, static_cast<DWORD>(GetWindowLongW(dialog, GWL_STYLE)), FALSE,
                       static_cast<DWORD>(GetWindowLongW(dialog, GWL_EXSTYLE)));
    const SIZE size = { minimum.right - minimum.left, minimum.bottom - minimum.top };
    return size;
}

/// <summary>
/// 前回のウィンドウを作業領域に収まる位置に戻す。復元できない場合はダイアログの初期配置を使う。
/// </summary>
/// <param name="dialog">位置と寸法を復元するダイアログ。</param>
/// <param name="bounds">前回閉じたときのスクリーン座標。</param>
void RestorePreviewBounds(HWND dialog, const RECT& bounds)
{
    if (IsRectEmpty(&bounds)) return;
    const HMONITOR monitor = MonitorFromRect(&bounds, MONITOR_DEFAULTTONULL);
    MONITORINFO info = { sizeof(info) };
    RECT intersection = {};
    if (!monitor || !GetMonitorInfoW(monitor, &info) ||
        !IntersectRect(&intersection, &bounds, &info.rcWork)) return;

    const RECT& work = info.rcWork;
    const LONG width = bounds.right - bounds.left;
    const LONG height = bounds.bottom - bounds.top;
    const SIZE minimum = MinimumPreviewSize(dialog);
    if (width < minimum.cx || height < minimum.cy ||
        width > work.right - work.left || height > work.bottom - work.top) return;

    const LONG x = (std::max)(work.left, (std::min)(bounds.left, work.right - width));
    const LONG y = (std::max)(work.top, (std::min)(bounds.top, work.bottom - height));
    SetWindowPos(dialog, NULL, x, y, width, height, SWP_NOZORDER | SWP_NOACTIVATE);
}

/// <summary>
/// リサイズグリップを右下に固定し、スクロールバーと重ならないようにページ表示領域を配置する。
/// </summary>
void LayoutPreview(HWND dialog)
{
    RECT client = {}, gripBounds = {};
    GetClientRect(dialog, &client);
    const HWND grip = GetDlgItem(dialog, IDC_AXTXT_PREVIEW_GRIP);
    GetWindowRect(grip, &gripBounds);
    const LONG gripWidth = gripBounds.right - gripBounds.left;
    const LONG gripHeight = gripBounds.bottom - gripBounds.top;

    RECT viewArea = { 8, 42, 8, 8 };
    RECT closeArea = { 63, 8, 55, 14 };
    MapDialogRect(dialog, &viewArea);
    MapDialogRect(dialog, &closeArea);
    MoveWindow(GetDlgItem(dialog, IDC_AXTXT_PREVIEW_VIEW), viewArea.left, viewArea.top,
               client.right - viewArea.left - viewArea.right,
               client.bottom - viewArea.top - (std::max)(viewArea.bottom, gripHeight), TRUE);
    MoveWindow(GetDlgItem(dialog, IDCANCEL), client.right - closeArea.left, closeArea.top,
               closeArea.right, closeArea.bottom, TRUE);
    MoveWindow(grip, client.right - gripWidth, client.bottom - gripHeight, gripWidth, gripHeight, TRUE);
}

/// <summary>
/// プレビューの初期化、ページ移動、倍率変更と出典リンクの操作を処理する。
/// </summary>
/// <param name="dialog">プレビューダイアログ。</param>
/// <param name="message">Windows メッセージ。</param>
/// <param name="parameter">コマンド ID や通知元を含む第1引数。</param>
/// <param name="context">初期化時の Preview のアドレス、またはメッセージの第2引数。</param>
/// <returns>
/// 処理したメッセージの場合は TRUE。
/// </returns>
INT_PTR CALLBACK PreviewDialog(HWND dialog, UINT message, WPARAM parameter, LPARAM context)
{
    if (message == WM_INITDIALOG) {
        Preview* preview = reinterpret_cast<Preview*>(context);
        SetWindowLongPtrW(dialog, DWLP_USER, context);
        const HWND zoom = GetDlgItem(dialog, IDC_AXTXT_PREVIEW_ZOOM);
        SendMessageW(zoom, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(preview->fitText.c_str()));
        for (size_t i = 1; i < ARRAYSIZE(zoomLevels); ++i) {
            wchar_t label[8] = {};
            swprintf_s(label, L"%d%%", zoomLevels[i]);
            SendMessageW(zoom, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label));
        }
        SendMessageW(zoom, CB_SETCURSEL, preview->state.zoomIndex, 0);
        LayoutPreview(dialog);
        const HWND view = GetDlgItem(dialog, IDC_AXTXT_PREVIEW_VIEW);
        if (!SetWindowSubclass(view, PreviewView, 0, reinterpret_cast<DWORD_PTR>(preview))) {
            EndDialog(dialog, InternalError);
            return TRUE;
        }
        RestorePreviewBounds(dialog, preview->state.bounds);
        UpdateView(view, *preview, true);
        UpdatePageControls(dialog, *preview);
        return TRUE;
    }

    Preview* preview = reinterpret_cast<Preview*>(GetWindowLongPtrW(dialog, DWLP_USER));
    if (!preview) return FALSE;
    const HWND view = GetDlgItem(dialog, IDC_AXTXT_PREVIEW_VIEW);
    if (message == WM_SIZE && parameter != SIZE_MINIMIZED) {
        LayoutPreview(dialog);
        return TRUE;
    }
    if (message == WM_GETMINMAXINFO) {
        const SIZE minimum = MinimumPreviewSize(dialog);
        MINMAXINFO* limits = reinterpret_cast<MINMAXINFO*>(context);
        limits->ptMinTrackSize.x = minimum.cx;
        limits->ptMinTrackSize.y = minimum.cy;
        return TRUE;
    }
    if (message == WM_CLOSE || (message == WM_COMMAND && LOWORD(parameter) == IDCANCEL)) {
        if (!GetWindowRect(dialog, &preview->state.bounds)) SetRectEmpty(&preview->state.bounds);
        previousPreview = preview->state;
        EndDialog(dialog, Success);
        return TRUE;
    }

    if (message == WM_NOTIFY && parameter == IDC_AXTXT_PREVIEW_SOURCE) {
        const NMHDR& notification = *reinterpret_cast<const NMHDR*>(context);
        if (notification.code == NM_CLICK || notification.code == NM_RETURN) {
            const NMLINK& link = *reinterpret_cast<const NMLINK*>(context);
            const HINSTANCE opened = ShellExecuteW(dialog, L"open", link.item.szUrl, NULL, NULL, SW_SHOWNORMAL);
            if (reinterpret_cast<INT_PTR>(opened) <= 32)
                MessageBoxW(dialog, preview->sourceError.c_str(), preview->title.c_str(), MB_OK | MB_ICONERROR);
            return TRUE;
        }
    }
    if (message != WM_COMMAND) return FALSE;
    switch (LOWORD(parameter)) {
    case IDC_AXTXT_PREVIEW_ZOOM:
        if (HIWORD(parameter) == CBN_SELCHANGE) {
            const LRESULT choice = SendDlgItemMessageW(dialog, IDC_AXTXT_PREVIEW_ZOOM, CB_GETCURSEL, 0, 0);
            if (choice >= 0 && static_cast<size_t>(choice) < ARRAYSIZE(zoomLevels)) {
                preview->state.zoomIndex = static_cast<size_t>(choice);
                UpdateView(view, *preview, true);
            }
        }
        return TRUE;
    case IDC_AXTXT_PREVIEW_PREVIOUS:
    case IDC_AXTXT_PREVIEW_NEXT: {
        const bool next = LOWORD(parameter) == IDC_AXTXT_PREVIEW_NEXT;
        const size_t current = preview->state.page;
        if (next ? current + 2 >= preview->document.boundaries.size() : current == 0) return TRUE;
        const size_t page = next ? current + 1 : current - 1;
        ComPtr<IWICBitmap> bitmap;
        HRESULT status = E_FAIL;
        try {
            status = RenderPageBitmap(preview->document, page, preview->wic.Get(), bitmap.GetAddressOf());
        } catch (const std::bad_alloc&) {
        }
        if (FAILED(status)) {
            MessageBoxW(dialog, preview->errorText.c_str(), L"AXTXT", MB_OK | MB_ICONERROR);
            return TRUE;
        }
        preview->bitmap.Swap(bitmap);
        preview->state.page = page;
        UpdatePageControls(dialog, *preview);
        UpdateView(view, *preview, true);
        return TRUE;
    }
    }
    return FALSE;
}

}

Result ShowDocumentPreview(HINSTANCE module, HWND parent, const Settings& settings)
try {
    // 出典リンクを開くときに、STA を必要とするシェル拡張も使用できるようにする。
    ComScope com(COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    if (!com.Ready()) return InternalError;
    INITCOMMONCONTROLSEX controls = { sizeof(controls), ICC_LINK_CLASS };
    if (!InitCommonControlsEx(&controls)) return InternalError;
    Preview preview;
    preview.document.settings = settings;
    preview.errorText = LoadSpiString(module, IDS_AXTXT_PREVIEW_ERROR);
    preview.fitText = LoadSpiString(module, IDS_AXTXT_PREVIEW_FIT);
    preview.title = LoadSpiString(module, IDS_AXTXT_PREVIEW_TITLE);
    preview.sourceError = LoadSpiString(module, IDS_AXTXT_PREVIEW_SOURCE_ERROR);
    const HRSRC textResource = FindResource(module, MAKEINTRESOURCE(IDR_AXTXT_PREVIEW_TEXT), RT_RCDATA);
    if (!textResource) return ReadError;
    const HGLOBAL resource = LoadResource(module, textResource);
    const char* text = resource ? static_cast<const char*>(LockResource(resource)) : NULL;
    if (!text) return ReadError;
    const std::vector<char> bytes(text, text + SizeofResource(module, textResource));
    // 内蔵リソースは青空文庫が配布する Shift_JIS の TXT。
    if (!DecodeText(bytes, Cp932, settings.priority, preview.document.text)) return ReadError;
    const Result layout = Paginate(preview.document);
    if (layout != Success) return layout;
    preview.state = previousPreview;
    preview.state.page = (std::min)(preview.state.page, preview.document.boundaries.size() - 2);

    HRESULT status = CoCreateInstance(CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER,
                                      IID_PPV_ARGS(preview.wic.GetAddressOf()));
    if (SUCCEEDED(status))
        status = RenderPageBitmap(preview.document, preview.state.page, preview.wic.Get(), preview.bitmap.GetAddressOf());
    if (FAILED(status)) return InternalError;
    const INT_PTR result = DialogBoxParamW(module, MAKEINTRESOURCEW(IDD_AXTXT_PREVIEW), parent, PreviewDialog,
                                           reinterpret_cast<LPARAM>(&preview));
    return result == Success ? Success : InternalError;
} catch (const std::bad_alloc&) {
    // 呼び出し元の設定画面と未保存の入力を保持したままエラーを表示する。
    return OutOfMemory;
}

}
