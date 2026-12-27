#pragma once

#include "common.h"
#include <d2d1.h>

namespace axtxt {

/// <summary>
/// HTML の文字コードを決定し、改ページで使う文書を準備する。
/// </summary>
/// <param name="document">ファイルパスと文書設定を持つ文書。</param>
/// <param name="bytes">HTML ファイルから読み込んだバイト列。</param>
/// <returns>
/// 本文を変換できた場合は Success、文字コードが不正な場合は InvalidData。
/// </returns>
Result ReadHtml(Document& document, const std::vector<char>& bytes);

/// <summary>
/// HTML を本文幅でレイアウトし、本文領域に応じてページ境界を格納する。
/// </summary>
/// <param name="document">ReadHtml で準備した文書。</param>
/// <param name="width">本文領域の幅（ピクセル）。</param>
/// <param name="height">ページ番号欄を除いた本文領域の高さ（ピクセル）。</param>
/// <returns>
/// ページ境界を作れた場合は Success、組版できない場合は対応するエラー。
/// </returns>
Result PaginateHtml(Document& document, float width, float height);

/// <summary>
/// 指定されたページの HTML 本文を描画する。
/// </summary>
/// <param name="document">改ページ済みの HTML 文書。</param>
/// <param name="page">0 始まりのページ番号。</param>
/// <param name="target">描画中の Direct2D 描画先。</param>
/// <param name="x">本文の描画開始位置の X 座標。</param>
/// <param name="y">本文の描画開始位置の Y 座標。</param>
/// <param name="width">本文領域の幅（ピクセル）。</param>
/// <param name="height">本文領域の高さ（ピクセル）。</param>
/// <returns>
/// 描画できた場合は S_OK、失敗した場合は対応する HRESULT。
/// </returns>
HRESULT DrawHtmlPage(const Document& document, size_t page, ID2D1RenderTarget* target,
                     float x, float y, float width, float height);

}