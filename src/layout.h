#pragma once

#include "common.h"
#include <wincodec.h>

namespace axtxt {

/// <summary>
/// WIC のために COM を初期化し、既に初期化されたホストのアパートメントも使用する。
/// </summary>
struct ComScope {
    /// <summary>
    /// 呼び出しスレッドに指定された COM アパートメントを初期化する。
    /// </summary>
    /// <param name="apartment">COINIT のアパートメント種別と初期化フラグ。</param>
    explicit ComScope(DWORD apartment = COINIT_MULTITHREADED) : status(CoInitializeEx(NULL, apartment)) {}
    /// <summary>
    /// このオブジェクトが成功させた COM の初期化に対応して終了処理を行う。
    /// </summary>
    ~ComScope() { if (SUCCEEDED(status)) CoUninitialize(); }
    /// <summary>
    /// 現在のスレッドで COM を利用できるかを調べる。
    /// </summary>
    /// <returns>
    /// 初期化に成功した場合、またはホストの異なるアパートメントを利用できる場合は true。
    /// </returns>
    bool Ready() const { return SUCCEEDED(status) || status == RPC_E_CHANGED_MODE; }

    /// <summary>
    /// CoInitializeEx の戻り値。呼び出し元で初期化の失敗理由を参照できる。
    /// </summary>
    HRESULT status;
private:
    /// <summary>
    /// コピーによる COM 終了処理の重複を防ぐ。
    /// </summary>
    ComScope(const ComScope&);
    /// <summary>
    /// 代入による初期化結果の上書きを防ぐ。
    /// </summary>
    ComScope& operator=(const ComScope&);
};

/// <summary>
/// 0 始まりのページ番号を指定し、Susie 出力とプレビューで共通のページ画像を描画する。
/// </summary>
/// <param name="document">改ページ済みの文書。</param>
/// <param name="page">0 始まりのページ番号。</param>
/// <param name="wic">ページ画像の作成に使う WIC ファクトリ。</param>
/// <param name="output">成功時に描画済み画像を受け取る。呼び出し元が解放する。</param>
/// <returns>
/// 成功時は S_OK、範囲外のページや描画失敗の場合は対応する HRESULT。
/// </returns>
HRESULT RenderPageBitmap(const Document& document, size_t page, IWICImagingFactory* wic, IWICBitmap** output);

}
