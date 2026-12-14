#pragma once

#include "common.h"

namespace axtxt {

/// <summary>
/// SPI の文字列リソースから表示文字列を読み込む。
/// </summary>
/// <param name="module">文字列リソースを持つ SPI のハンドル。</param>
/// <param name="id">文字列リソースの ID。</param>
/// <returns>
/// リソースの文字列。見つからない場合は空文字列。
/// </returns>
std::wstring LoadSpiString(HINSTANCE module, UINT id);

/// <summary>
/// 検証済みの共通文書設定で内蔵文書を描画し、モーダルのプレビューを開く。
/// </summary>
/// <param name="module">プレビューのダイアログと内蔵本文を持つ SPI のハンドル。</param>
/// <param name="parent">設定ダイアログのウィンドウ。</param>
/// <param name="settings">編集中の共通文書設定。</param>
/// <returns>
/// 成功時は Success、読み込みや描画に失敗した場合は対応するエラー。
/// </returns>
Result ShowDocumentPreview(HINSTANCE module, HWND parent, const Settings& settings);

/// <summary>
/// SPI と同名の INI を編集するモーダルダイアログを開く。
/// </summary>
/// <param name="module">ダイアログリソースを持つ SPI のハンドル。</param>
/// <param name="parent">ホストの親ウィンドウ。</param>
/// <param name="path">保存先の INI のパス。</param>
/// <param name="extensions">保存に成功した場合に更新後の拡張子一覧を受け取る。</param>
/// <returns>
/// OK で閉じた場合は Success、キャンセルした場合は Cancelled、表示できない場合はエラー。
/// </returns>
Result EditSpiConfiguration(HINSTANCE module, HWND parent, const std::wstring& path,
                            std::vector<std::wstring>& extensions);

}
