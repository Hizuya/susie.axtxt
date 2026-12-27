#include "configuration.h"
#include "html.h"
#include "resource.h"
#include <winver.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <memory>
#include <new>
#include <limits>

namespace {

using namespace axtxt;

/// <summary>
/// 仮想 BMP ごとにホストへ返す Susie ABI の構造体。
/// </summary>
// TORO 氏の .sph 仕様では4項目が64ビットになり、末尾に4バイトの余白が付く。
#pragma pack(push, 1)
template<typename Char>
struct ArchiveEntry {
    char method[8];
    ULONG_PTR position;
    ULONG_PTR compressedSize;
    ULONG_PTR fileSize;
    ULONG_PTR timestamp;
    Char path[200];
    Char filename[200];
    DWORD crc;
#ifdef _WIN64
    char padding[4];
#endif
};
#pragma pack(pop)

using FileInfo = ArchiveEntry<char>;
using FileInfoW = ArchiveEntry<wchar_t>;

static_assert(sizeof(FileInfo) == (sizeof(void*) == 8 ? 448 : 428) &&
              offsetof(FileInfo, filename) == (sizeof(void*) == 8 ? 240 : 224),
              "Unexpected Susie fileInfo layout.");
static_assert(sizeof(FileInfoW) == (sizeof(void*) == 8 ? 848 : 828) &&
              offsetof(FileInfoW, filename) == (sizeof(void*) == 8 ? 440 : 424),
              "Unexpected Susie fileInfoW layout.");

/// <summary>
/// ホストがゼロ以外を返した場合は処理を中断する。
/// </summary>
typedef int (WINAPI *ProgressCallback)(int current, int total, LONG_PTR data);

/// <summary>
/// この SPI のモジュールハンドル。実際のファイル名から SPI の INI のパスを決める。
/// </summary>
HMODULE moduleHandle;
/// <summary>
/// SPI を読み込んだ後、設定画面や公開 API が最初に参照するときにプラグイン設定を初期化する。
/// </summary>
INIT_ONCE pluginSettingsOnce = INIT_ONCE_STATIC_INIT;
/// <summary>
/// 設定画面で変更できる、公開 API 用のプラグイン設定。
/// </summary>
PluginSettings pluginSettings;
/// <summary>
/// 設定保存による更新と、公開 API からの参照を排他する。
/// </summary>
SRWLOCK pluginSettingsLock = SRWLOCK_INIT;
/// <summary>
/// 同じ SPI の設定ダイアログを同時に複数開かないようにする。
/// </summary>
SRWLOCK settingsDialogLock = SRWLOCK_INIT;
/// <summary>
/// cachedPath、cachedFormat、cachedDocument へのアクセスを保護する。
/// </summary>
SRWLOCK cacheLock = SRWLOCK_INIT;
/// <summary>
/// 直近にキャッシュした書庫を特定する絶対パス。
/// </summary>
std::wstring cachedPath;
/// <summary>
/// キャッシュした文書を読み取ったときの形式。
/// </summary>
DocumentFormat cachedFormat = DocumentFormat::Unsupported;
/// <summary>
/// 本文、Markdown の表示ブロックまたは HTML の組版結果、ページ境界を呼び出し間で保持する。
/// </summary>
std::shared_ptr<const Document> cachedDocument;

/// <summary>
/// メモリー書庫の改ページ結果と、後続の呼び出しの照合に使う入力のコピー。
/// ホスト側のアドレスは識別にだけ使い、呼び出しが終わった後は参照しない。
/// </summary>
struct MemoryArchive {
    ULONG_PTR address;
    std::vector<char> bytes;
    Document document;
};

using MemoryArchivePtr = std::shared_ptr<const MemoryArchive>;
SRWLOCK memoryArchivesLock = SRWLOCK_INIT;
std::vector<MemoryArchivePtr> memoryArchives;

/// <summary>
/// Susie ABI を通じてホストへ返すまで、移動可能な HLOCAL を所有する。
/// </summary>
class LocalBuffer {
public:
    /// <summary>
    /// ゼロで初期化した領域を確保してロックし、書庫一覧の終端もゼロのままにする。
    /// </summary>
    /// <param name="size">確保するバイト数。</param>
    explicit LocalBuffer(SIZE_T size) : handle_(LocalAlloc(LHND, size))
    {
        pointer_ = handle_ ? LocalLock(handle_) : NULL;
    }
    /// <summary>
    /// 確保、描画、中断のエラーで戻るときに領域を解放する。
    /// </summary>
    ~LocalBuffer()
    {
        if (pointer_) LocalUnlock(handle_);
        if (handle_) LocalFree(handle_);
    }
    /// <summary>
    /// 所有権を移すまでの間、ロック済みの領域を参照できるようにする。
    /// </summary>
    /// <returns>
    /// ロック済みの領域へのポインター。確保できなかった場合や所有権の移動後は NULL。
    /// </returns>
    void* Data() const { return pointer_; }
    /// <summary>
    /// 確保した領域のロックを解除し、所有権をホストに渡す。
    /// </summary>
    /// <returns>
    /// ホストに所有権を渡すメモリハンドル。
    /// </returns>
    HLOCAL Release()
    {
        LocalUnlock(handle_);
        HLOCAL result = handle_;
        handle_ = NULL;
        pointer_ = NULL;
        return result;
    }
private:
    /// <summary>
    /// 同じ HLOCAL を2つのオブジェクトが所有しないようにする。
    /// </summary>
    LocalBuffer(const LocalBuffer&);
    /// <summary>
    /// 代入によるハンドルの二重所有を防ぐ。
    /// </summary>
    LocalBuffer& operator=(const LocalBuffer&);
    HLOCAL handle_;
    void* pointer_;
};

/// <summary>
/// ホストが実際に読み込んだ SPI のパスを取得する。
/// </summary>
/// <returns>
/// SPI の絶対パス。取得できない場合は空文字列。
/// </returns>
std::wstring PluginPath()
{
    std::wstring path(MAX_PATH, L'\0');
    for (;;) {
        const DWORD length = GetModuleFileNameW(moduleHandle, &path[0], static_cast<DWORD>(path.size()));
        if (!length) return std::wstring();
        if (length < path.size()) {
            path.resize(length);
            break;
        }
        if (path.size() >= 32768) return std::wstring();
        path.resize(path.size() * 2);
    }
    return path;
}

/// <summary>
/// ホストが実際に読み込んだ SPI の隣にある同名の INI を探す。
/// </summary>
/// <returns>
/// SPI の拡張子を .ini に置き換えたパス。取得できない場合は空文字列。
/// </returns>
std::wstring IniPath()
{
    std::wstring path = PluginPath();
    if (path.empty()) return path;
    // フォルダー名にもピリオドが含まれ得るため、ファイル名の拡張子だけを置き換える。
    const size_t dot = path.find_last_of(L'.');
    const size_t slash = path.find_last_of(L"\\/");
    if (dot != std::wstring::npos && (slash == std::wstring::npos || dot > slash)) path.resize(dot);
    return path + L".ini";
}

/// <summary>
/// SPI のバージョンリソースから表示に使う3項目を取得する。
/// </summary>
/// <param name="separator">項目を区切る文字列。</param>
/// <returns>
/// ファイルの説明、バージョン、著作権を連結した文字列。取得できない場合は空文字列。
/// </returns>
std::wstring VersionText(const wchar_t* separator)
{
    const std::wstring path = PluginPath();
    if (path.empty()) return std::wstring();

    DWORD unused = 0;
    const DWORD size = GetFileVersionInfoSizeW(path.c_str(), &unused);
    if (!size) return std::wstring();
    std::vector<BYTE> version(size);
    if (!GetFileVersionInfoW(path.c_str(), 0, size, version.data())) return std::wstring();

    void* value = NULL;
    UINT length = 0;
    if (!VerQueryValueW(version.data(), L"\\VarFileInfo\\Translation", &value, &length) ||
        length < 2 * sizeof(WORD)) return std::wstring();
    const WORD* translation = static_cast<const WORD*>(value);
    wchar_t table[32];
    swprintf_s(table, L"\\StringFileInfo\\%04x%04x\\",
               static_cast<unsigned int>(translation[0]), static_cast<unsigned int>(translation[1]));

    const wchar_t* const fields[] = { L"FileDescription", L"FileVersion", L"LegalCopyright" };
    std::wstring text;
    for (size_t i = 0; i < _countof(fields); ++i) {
        const std::wstring key = std::wstring(table) + fields[i];
        if (!VerQueryValueW(version.data(), key.c_str(), &value, &length) || length <= 1)
            return std::wstring();
        if (i != 0) text += separator;
        if (i == 1) text += LoadSpiString(moduleHandle, IDS_AXTXT_VERSION_PREFIX);
        text += static_cast<const wchar_t*>(value);
    }
    return text;
}

/// <summary>
/// バージョン情報を表示し、本文からボタン列まで同じシステム背景色を適用する。
/// </summary>
INT_PTR CALLBACK AboutDialog(HWND dialog, UINT message, WPARAM parameter, LPARAM context)
{
    switch (message) {
    case WM_INITDIALOG:
        SetDlgItemTextW(dialog, IDC_AXTXT_ABOUT_TEXT, reinterpret_cast<LPCWSTR>(context));
        return TRUE;
    case WM_CTLCOLORDLG:
        return reinterpret_cast<INT_PTR>(GetSysColorBrush(COLOR_WINDOW));
    case WM_CTLCOLORSTATIC: {
        const HDC dc = reinterpret_cast<HDC>(parameter);
        SetTextColor(dc, GetSysColor(COLOR_WINDOWTEXT));
        SetBkColor(dc, GetSysColor(COLOR_WINDOW));
        return reinterpret_cast<INT_PTR>(GetSysColorBrush(COLOR_WINDOW));
    }
    case WM_COMMAND:
        if (LOWORD(parameter) != IDOK && LOWORD(parameter) != IDCANCEL) return FALSE;
        // OK と Esc はタイトルバーから閉じた場合と同じ扱いにする。
        EndDialog(dialog, Success);
        return TRUE;
    case WM_CLOSE:
        EndDialog(dialog, Success);
        return TRUE;
    }
    return FALSE;
}

/// <summary>
/// SPI の INI からプラグイン設定を初期化する。
/// </summary>
/// <returns>
/// 初期化が完了した場合は TRUE、例外が発生した場合は FALSE。
/// </returns>
/// <remarks>
/// InitOnceExecuteOnce のコールバック引数は使用しない。
/// </remarks>
BOOL CALLBACK LoadPluginSettings(PINIT_ONCE, PVOID, PVOID*)
{
    try {
        PluginSettings settings;
        ReadPluginSettings(IniPath(), settings);
        pluginSettings = std::move(settings);
        return TRUE;
    } catch (...) {
        return FALSE;
    }
}

/// <summary>
/// プラグイン設定にアクセスする前に、一度だけ行う読み込みの完了を待つ。
/// </summary>
/// <returns>
/// プラグイン設定を利用できる場合は true。
/// </returns>
bool HavePluginSettings()
{
    return InitOnceExecuteOnce(&pluginSettingsOnce, LoadPluginSettings, NULL, NULL) != FALSE;
}

/// <summary>
/// 初期化済みの拡張子一覧から、文書の形式を判断する。
/// </summary>
/// <param name="path">判定する文書のパス。</param>
/// <returns>
/// 登録されている文書形式。該当しない拡張子の場合は Unsupported。
/// </returns>
DocumentFormat RegisteredFormat(const std::wstring& path)
{
    AcquireSRWLockShared(&pluginSettingsLock);
    const std::unique_ptr<SRWLOCK, decltype(&ReleaseSRWLockShared)> lock(&pluginSettingsLock, ReleaseSRWLockShared);
    return FormatForPath(pluginSettings, path);
}

/// <summary>
/// SPI の設定画面を開き、保存したプラグイン設定を次の公開 API 呼び出しに反映する。
/// </summary>
/// <param name="parent">ホストの親ウィンドウ。</param>
/// <returns>
/// 正常に閉じた場合は Success。設定画面を開けない場合は対応するエラー。
/// </returns>
Result ShowConfiguration(HWND parent)
{
    if (!TryAcquireSRWLockExclusive(&settingsDialogLock)) return Cancelled;
    const std::unique_ptr<SRWLOCK, decltype(&ReleaseSRWLockExclusive)> lock(
        &settingsDialogLock, ReleaseSRWLockExclusive);
    if (!HavePluginSettings()) return OutOfMemory;
    PluginSettings settings;
    const Result status = EditSpiConfiguration(moduleHandle, parent, IniPath(), settings);
    if (status == Success) {
        AcquireSRWLockExclusive(&pluginSettingsLock);
        pluginSettings = std::move(settings);
        ReleaseSRWLockExclusive(&pluginSettingsLock);
    }
    return status == Cancelled ? Success : status;
}

/// <summary>
/// メタデータの文字列を、終端の NUL を入れる余地を残してコピーする。
/// </summary>
/// <param name="text">NUL 終端のコピー元文字列。</param>
/// <param name="buffer">コピー先のバッファ。</param>
/// <param name="capacity">終端の NUL を含むバッファ容量。1 以上を指定する。</param>
/// <returns>
/// 終端の NUL を除いた、コピーした文字単位の数。
/// </returns>
template<typename Char>
int CopyInfo(const Char* text, Char* buffer, int capacity)
{
    const int length = static_cast<int>(std::char_traits<Char>::length(text));
    const int count = length < capacity ? length : capacity - 1;
    std::char_traits<Char>::copy(buffer, text, count);
    buffer[count] = 0;
    return count;
}

/// <summary>
/// リソースの UTF-16 文字列を Susie の ANSI バッファに変換して返す。
/// </summary>
/// <param name="text">返す表示文字列。</param>
/// <param name="buffer">ホストから渡されたバッファ。</param>
/// <param name="capacity">終端の NUL を含むバッファ容量。</param>
/// <returns>
/// コピーしたバイト数。文字列が空か、変換できなければゼロ。
/// </returns>
int CopyInfo(LPCWSTR text, LPSTR buffer, int capacity)
{
    const int bytes = WideCharToMultiByte(CP_ACP, 0, text, -1, NULL, 0, NULL, NULL);
    if (bytes <= 1) return 0;
    std::vector<char> ansi(bytes);
    if (!WideCharToMultiByte(CP_ACP, 0, text, -1, ansi.data(), bytes, NULL, NULL)) return 0;
    return CopyInfo(ansi.data(), buffer, capacity);
}

/// <summary>
/// 仮想書庫の項目名を、1 始まりのページ番号から組み立てる。
/// </summary>
/// <param name="name">項目名の格納先。</param>
/// <param name="position">1 始まりのページ番号。</param>
/// <returns>
/// 項目名の書式化に成功した場合は true。
/// </returns>
bool PageName(char (&name)[200], DWORD position)
{
    return sprintf_s(name, "page%06lu.bmp", position) > 0;
}

/// <summary>
/// 仮想書庫の項目名を UTF-16 で組み立てる。
/// </summary>
bool PageName(wchar_t (&name)[200], DWORD position)
{
    return swprintf_s(name, L"page%06lu.bmp", position) > 0;
}

/// <summary>
/// ANSI の Susie API が受け取ったパスを UTF-16 に変換する。
/// </summary>
std::wstring HostPath(LPCSTR path)
{
    return AnsiPath(path);
}

/// <summary>
/// Unicode の Susie API が受け取ったパスを内部の文字列にする。
/// </summary>
std::wstring HostPath(LPCWSTR path)
{
    return path ? std::wstring(path) : std::wstring();
}

/// <summary>
/// Windows のファイル時刻を、Susie の書庫項目に格納する秒単位の値に変換する。
/// </summary>
/// <param name="lastWrite">元ファイルの Windows 更新日時。</param>
/// <returns>
/// Unix エポックからの秒数。対象の Susie ABI で表現できない場合はゼロ。
/// </returns>
ULONG_PTR ArchiveTimestamp(const FILETIME& lastWrite)
{
    // Windows と Unix の基準時刻の差を 100 ナノ秒単位で表した値。
    const ULONGLONG unixEpoch = 116444736000000000ULL;
    const ULONGLONG ticksPerSecond = 10000000ULL;
    ULARGE_INTEGER ticks;
    ticks.LowPart = lastWrite.dwLowDateTime;
    ticks.HighPart = lastWrite.dwHighDateTime;
    if (ticks.QuadPart < unixEpoch) return 0;
    const ULONGLONG seconds = (ticks.QuadPart - unixEpoch) / ticksPerSecond;
    return seconds <= (std::numeric_limits<ULONG_PTR>::max)() ? static_cast<ULONG_PTR>(seconds) : 0;
}

/// <summary>
/// 生成する BMP 1枚分の固定長メタデータを設定する。
/// </summary>
/// <param name="info">項目情報の格納先。</param>
/// <param name="page">1 始まりのページ番号。</param>
/// <param name="document">ページのサイズと更新日時を持つ文書。</param>
/// <param name="memory">メモリー入力の書庫。ディスク入力では NULL。</param>
template<typename Char>
void DescribePage(ArchiveEntry<Char>& info, DWORD page, const Document& document, const MemoryArchive* memory)
{
    ZeroMemory(&info, sizeof(info));
    strcpy_s(info.method, "stored");
    info.position = memory ? page - 1 : page;
    info.fileSize = BitmapSize(document.settings);
    // メモリー入力では position バイト進めたポインターと、残りのバイト数をホストに指定させる。
    info.compressedSize = memory ? memory->bytes.size() - info.position : info.fileSize;
    info.timestamp = document.timestamp;
    PageName(info.filename, page);
}

/// <summary>
/// 現在の文書データを取得する。必要なら本文を読み、文字コード変換と改ページを済ませてから公開する。
/// </summary>
/// <param name="path">読み込み対象の絶対パス。</param>
/// <param name="reload">本文と設定を読み直す場合は true。</param>
/// <param name="result">読み込み済み文書の格納先。空の共有ポインターを渡す。</param>
/// <returns>
/// 成功時は Success、登録、設定、読み込み、変換、改ページの失敗時は対応するエラー。
/// </returns>
Result OpenDocument(const std::wstring& path, bool reload, std::shared_ptr<const Document>& result)
{
    if (!HavePluginSettings()) return OutOfMemory;
    const DocumentFormat format = RegisteredFormat(path);
    if (format == DocumentFormat::Unsupported) return Unsupported;
    // 個別ページの要求ではキャッシュを使い、新たな書庫一覧の要求では本文と設定を読み直す。
    if (!reload) {
        AcquireSRWLockShared(&cacheLock);
        if (cachedDocument && cachedFormat == format && Equal(cachedPath, path)) result = cachedDocument;
        ReleaseSRWLockShared(&cacheLock);
        if (result) return Success;
    }

    // 他の呼び出しが既存の文書データを使い続けられるよう、差し替え用のデータはロックの外で作る。
    std::shared_ptr<Document> document = std::make_shared<Document>();
    InputLimits limits;
    Result status = ReadDocumentSettings(IniPath(), path, document->settings, &limits, format);
    if (status != Success) return status;
    {
        std::vector<char> bytes;
        bool missing;
        FILETIME lastWrite = {};
        status = ReadBytes(path, bytes, missing, &lastWrite, limits.fileBytes);
        if (status != Success) return status;
        if (format == DocumentFormat::Html) {
            document->sourcePath = path;
            status = ReadHtml(*document, bytes);
            if (status != Success) return status;
        } else if (!DecodeText(bytes, document->settings.encoding, document->settings.priority, document->text)) {
            return InvalidData;
        }
        document->timestamp = ArchiveTimestamp(lastWrite);
    }
    if (format == DocumentFormat::Markdown) {
        document->sourcePath = path;
        status = ParseMarkdown(*document);
        if (status != Success) return status;
    }
    status = Paginate(*document);
    if (status != Success) return status;

    // 文字列の確保が失敗し得るので、ロックを取得する前に作成しておく。
    std::wstring key = path;
    AcquireSRWLockExclusive(&cacheLock);
    cachedPath.swap(key);
    cachedFormat = format;
    cachedDocument = document;
    ReleaseSRWLockExclusive(&cacheLock);
    result = document;
    return Success;
}

/// <summary>
/// 入力形式 1 の呼び出しが渡すポインターとバイト数を検証する。
/// 空の TXT を表すには、非 NULL のポインターとサイズ 0 を渡す。
/// </summary>
bool ValidMemoryInput(const void* source, LONG_PTR length)
{
    return source && length >= 0 && length <= kMaxInputBytes;
}

/// <summary>
/// 最近の改ページ結果を、指定した件数と元の入力バイト数の合計まで保持する。
/// </summary>
void RememberMemoryArchive(const MemoryArchivePtr& archive, const InputLimits& limits)
{
    AcquireSRWLockExclusive(&memoryArchivesLock);
    const std::unique_ptr<SRWLOCK, decltype(&ReleaseSRWLockExclusive)> lock(
        &memoryArchivesLock, ReleaseSRWLockExclusive);

    const auto existing = std::find_if(memoryArchives.begin(), memoryArchives.end(),
        [&archive](const MemoryArchivePtr& entry) { return entry->address == archive->address; });
    if (existing == memoryArchives.end()) {
        memoryArchives.insert(memoryArchives.begin(), archive);
    } else {
        std::rotate(memoryArchives.begin(), existing, existing + 1);
        memoryArchives.front() = archive;
    }

    ULONGLONG remaining = limits.memoryArchiveBytes;
    const size_t count = (std::min)(memoryArchives.size(), limits.memoryArchiveCount);
    size_t keep = 0;
    for (; keep < count && memoryArchives[keep]->bytes.size() <= remaining; ++keep)
        remaining -= memoryArchives[keep]->bytes.size();
    memoryArchives.resize(keep);
}

/// <summary>
/// 一覧を取得したときのバッファ位置と、今回渡されたポインターからページを特定する。
/// GetFile は position でずらしたポインターと残りバイト数を受け取る。
/// コピーされたバッファは、渡された範囲で書庫を一意に特定できる場合に照合する。
/// </summary>
MemoryArchivePtr FindMemoryArchive(const void* source, size_t length, size_t& position, bool matchCopy)
{
    std::vector<MemoryArchivePtr> recent;
    {
        AcquireSRWLockShared(&memoryArchivesLock);
        const std::unique_ptr<SRWLOCK, decltype(&ReleaseSRWLockShared)> lock(
            &memoryArchivesLock, ReleaseSRWLockShared);
        recent = memoryArchives;
    }

    const ULONG_PTR address = reinterpret_cast<ULONG_PTR>(source);
    MemoryArchivePtr copied;
    size_t copiedPosition = 0;
    bool ambiguous = false;
    for (const auto& archive : recent) {
        if (!archive || length > archive->bytes.size()) continue;
        const size_t offset = archive->bytes.size() - length;
        if (offset >= archive->document.boundaries.size() - 1) continue;
        const bool sameAddress = address >= archive->address && address - archive->address == offset;
        if (!sameAddress && !matchCopy) continue;
        if (length && memcmp(source, archive->bytes.data() + offset, length) != 0) continue;
        if (sameAddress) {
            position = offset;
            return archive;
        }
        if (copied) ambiguous = true;
        copied = archive;
        copiedPosition = offset;
    }
    position = copiedPosition;
    return ambiguous ? MemoryArchivePtr() : copied;
}

/// <summary>
/// ファイル名を持たない入力をプレーンテキストとして読み込み、ページ境界を作る。
/// </summary>
Result OpenMemoryArchive(const void* source, LONG_PTR length, MemoryArchivePtr& result)
{
    if (!ValidMemoryInput(source, length)) return InvalidData;
    auto archive = std::make_shared<MemoryArchive>();
    archive->address = reinterpret_cast<ULONG_PTR>(source);
    Document& document = archive->document;
    document.timestamp = 0;
    InputLimits limits;
    Result status = ReadDocumentSettings(IniPath(), std::wstring(), document.settings, &limits);
    if (status != Success) return status;
    if (static_cast<ULONGLONG>(length) > limits.memoryArchiveBytes) return InvalidData;

    const char* data = static_cast<const char*>(source);
    archive->bytes.assign(data, data + length);
    if (!DecodeText(archive->bytes, document.settings.encoding, document.settings.priority, document.text))
        return InvalidData;
    status = Paginate(document);
    if (status != Success) return status;

    // position として使うページ番号を、渡されたバイト範囲で表せることを確認する。
    if (document.boundaries.size() - 2 > archive->bytes.size()) return InvalidData;
    RememberMemoryArchive(archive, limits);
    result = archive;
    return Success;
}

/// <summary>
/// 仮想書庫の項目配列を、末尾にゼロの終端項目を付けて返す。
/// </summary>
/// <param name="source">元ファイルのパスまたはメモリー入力のポインター。</param>
/// <param name="length">メモリー入力のバイト数。</param>
/// <param name="memoryInput">メモリー入力の場合は true。</param>
/// <param name="result">書庫一覧を格納した移動可能メモリのハンドルを受け取る。</param>
/// <returns>
/// 成功時は Success、文書を開けない場合や領域を確保できない場合は対応するエラー。
/// </returns>
template<typename Char>
int ArchiveInfo(const Char* source, LONG_PTR length, bool memoryInput, HLOCAL* result)
{
    MemoryArchivePtr archive;
    std::shared_ptr<const Document> document;
    const Result status = memoryInput ? OpenMemoryArchive(source, length, archive)
                                      : OpenDocument(FullPath(HostPath(source)), true, document);
    if (archive) document = std::shared_ptr<const Document>(archive, &archive->document);
    if (status != Success) return status;
    // 最後の境界は EOF を示す位置であり、ページには含めない。
    const size_t count = document->boundaries.size() - 1;
    if (count >= (std::numeric_limits<size_t>::max)() / sizeof(ArchiveEntry<Char>)) return OutOfMemory;
    LocalBuffer memory((count + 1) * sizeof(ArchiveEntry<Char>));
    auto entries = static_cast<ArchiveEntry<Char>*>(memory.Data());
    if (!entries) return OutOfMemory;
    for (size_t page = 0; page < count; ++page)
        DescribePage(entries[page], static_cast<DWORD>(page + 1), *document, archive.get());
    *result = memory.Release();
    return Success;
}

/// <summary>
/// 書庫内の正式な項目名を照合し、Susie のメタデータを設定する。
/// </summary>
/// <param name="source">元ファイルのパスまたはメモリー入力のポインター。</param>
/// <param name="length">ディスク入力ではゼロまたはページ番号。メモリー入力ではバイト数。</param>
/// <param name="filename">照合する仮想 BMP の項目名。</param>
/// <param name="flags">Susie のフラグ。0x80 が立っていれば大文字・小文字を無視する。</param>
/// <param name="info">項目情報の格納先。</param>
/// <returns>
/// 成功時は Success、項目名が不正またはページが範囲外の場合は InvalidData。文書を開けない場合は対応するエラー。
/// </returns>
template<typename Char>
int LookupFile(const Char* source, LONG_PTR length, const Char* filename, UINT flags, ArchiveEntry<Char>* info)
{
    const bool memoryInput = (flags & 7) == 1;
    // ページ番号を読み取る前に、接頭辞に続く文字が存在することを確認する。
    const std::wstring name = HostPath(filename);
    if (name.size() < 5) return InvalidData;
    wchar_t* suffix;
    const wchar_t* digits = name.c_str() + 4;
    const unsigned long number = wcstoul(digits, &suffix, 10);
    if (number == 0 || suffix == digits) return InvalidData;
    if (!memoryInput && length != 0 && static_cast<ULONG_PTR>(length) != number) return InvalidData;
    wchar_t expected[200];
    // 数値変換だけでは余分な文字を受理し得るため、項目名を正式な表記と比較する。
    if (!PageName(expected, number)) return InvalidData;
    if ((flags & 0x80) ? !Equal(name, expected) : name != expected) return InvalidData;

    MemoryArchivePtr archive;
    std::shared_ptr<const Document> document;
    if (memoryInput) {
        if (!ValidMemoryInput(source, length)) return InvalidData;
        size_t position = 0;
        archive = FindMemoryArchive(source, static_cast<size_t>(length), position, false);
        if (!archive) {
            const Result status = OpenMemoryArchive(source, length, archive);
            if (status != Success) return status;
        } else if (position != 0 && position != number - 1) {
            return InvalidData;
        }
        document = std::shared_ptr<const Document>(archive, &archive->document);
    } else {
        const Result status = OpenDocument(FullPath(HostPath(source)), false, document);
        if (status != Success) return status;
    }
    if (number >= document->boundaries.size()) return InvalidData;
    DescribePage(*info, number, *document, archive.get());
    return Success;
}

/// <summary>
/// 要求されたページだけを描画し、メモリーまたはディスクに出力する。
/// </summary>
/// <param name="source">元ファイルのパスまたはメモリー入力のポインター。</param>
/// <param name="length">ディスク入力ではページ番号。メモリー入力では渡された範囲のバイト数。</param>
/// <param name="memoryInput">メモリー入力の場合は true。</param>
/// <param name="destination">メモリーハンドルの格納先、または出力先の NUL 終端ディレクトリ名。</param>
/// <param name="memoryOutput">移動可能なメモリーに BMP を返す場合は true。</param>
/// <param name="progress">進捗コールバック。不要な場合は NULL。</param>
/// <param name="data">進捗コールバックに渡すホストの値。</param>
/// <returns>
/// 成功時は Success、コールバックが中断を要求した場合は Cancelled、その他の失敗時は対応するエラー。
/// </returns>
template<typename Char>
int ExtractPage(const Char* source, LONG_PTR length, bool memoryInput, Char* destination, bool memoryOutput,
                ProgressCallback progress, LONG_PTR data)
{
    HLOCAL* output = memoryOutput ? reinterpret_cast<HLOCAL*>(destination) : NULL;
    if (output) *output = NULL;
    if (memoryInput ? !ValidMemoryInput(source, length) : length < 1) return InvalidData;
    if (progress && progress(0, 1, data)) return Cancelled;

    LONG_PTR position = length;
    std::wstring sourcePath;
    std::shared_ptr<const Document> document;
    if (memoryInput) {
        size_t offset = 0;
        const auto archive = FindMemoryArchive(source, static_cast<size_t>(length), offset, true);
        if (!archive) return InvalidData;
        position = static_cast<LONG_PTR>(offset + 1);
        document = std::shared_ptr<const Document>(archive, &archive->document);
    } else {
        sourcePath = FullPath(HostPath(source));
        const Result status = OpenDocument(sourcePath, false, document);
        if (status != Success) return status;
    }
    if (static_cast<size_t>(position) >= document->boundaries.size()) return InvalidData;

    const DWORD size = BitmapSize(document->settings);
    LocalBuffer bitmap(size);
    if (!bitmap.Data()) return OutOfMemory;
    const Result status = RenderPage(*document, position - 1, static_cast<BYTE*>(bitmap.Data()));
    if (status != Success) return status;
    // 最後の進捗通知で中断された場合は、BMP を公開せず破棄する。
    if (progress && progress(1, 1, data)) return Cancelled;

    if (output) {
        *output = bitmap.Release();
        return Success;
    }

    std::wstring path = FullPath(HostPath(destination));
    if (path.empty()) return WriteError;
    if (path.back() != L'\\' && path.back() != L'/') path += L'\\';
    wchar_t filename[200];
    if (!PageName(filename, static_cast<DWORD>(position))) return InternalError;
    path += filename;
    if (Equal(path, sourcePath)) return WriteError;
    return WriteBytesAtomically(path, bitmap.Data(), size, true) ? Success : WriteError;
}

}

/// <summary>
/// ローダーロック中にファイル I/O を行わず、モジュールハンドルだけを保存する。
/// </summary>
/// <param name="instance">この SPI のモジュールハンドル。</param>
/// <param name="reason">Windows から通知された呼び出し理由。</param>
/// <returns>
/// 常に TRUE。
/// </returns>
/// <remarks>
/// 予約引数は使用しない。
/// </remarks>
BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH) moduleHandle = instance;
    return TRUE;
}

/// <summary>
/// Susie の書庫タイプ、SPI のバージョン情報、設定した拡張子ごとの情報を返す。
/// </summary>
/// <param name="index">取得する情報の番号。0 は書庫タイプ、1 は説明・バージョン・著作権、2 以降は拡張子のパターンと説明。</param>
/// <param name="buffer">情報の格納先。</param>
/// <param name="capacity">終端の NUL を含むバッファ容量。</param>
/// <returns>
/// 終端の NUL を除いて格納した文字単位の数。情報がない場合や引数が不正な場合はゼロ。
/// </returns>
template<typename Char>
static int PluginInfo(int index, Char* buffer, int capacity)
{
    if (!buffer || capacity <= 0 || index < 0) return 0;
    try {
        if (index == 0) return CopyInfo(L"00AM", buffer, capacity);
        if (index == 1) return CopyInfo(VersionText(L" ").c_str(), buffer, capacity);
        if (!HavePluginSettings()) return 0;
        AcquireSRWLockShared(&pluginSettingsLock);
        const std::unique_ptr<SRWLOCK, decltype(&ReleaseSRWLockShared)> lock(&pluginSettingsLock, ReleaseSRWLockShared);
        size_t extension = static_cast<size_t>((index - 2) / 2);
        const std::vector<std::wstring>* groups[] = {
            &pluginSettings.plainTextExtensions, &pluginSettings.markdownExtensions, &pluginSettings.htmlExtensions
        };
        for (const auto* group : groups) {
            if (extension >= group->size()) {
                extension -= group->size();
                continue;
            }
            if (index % 2)
                return CopyInfo(LoadSpiString(moduleHandle, IDS_AXTXT_TEXT_DOCUMENT).c_str(), buffer, capacity);
            const std::wstring pattern = L"*." + (*group)[extension];
            return CopyInfo(pattern.c_str(), buffer, capacity);
        }
        return 0;
    } catch (...) {
        return 0;
    }
}

/// <summary>
/// Susie のプラグイン情報を ANSI で返す。
/// </summary>
extern "C" int WINAPI GetPluginInfo(int index, LPSTR buffer, int capacity)
{
    return PluginInfo(index, buffer, capacity);
}

/// <summary>
/// Susie のプラグイン情報を UTF-16 で返す。
/// </summary>
extern "C" int WINAPI GetPluginInfoW(int index, LPWSTR buffer, int capacity)
{
    return PluginInfo(index, buffer, capacity);
}

/// <summary>
/// ホストが対応形式を調べるときは、本文を読み込まずに拡張子だけで判定する。
/// </summary>
/// <param name="filename">判定するファイルの NUL 終端パス。</param>
/// <returns>
/// 拡張子が登録済みなら 1、それ以外はゼロ。
/// </returns>
/// <remarks>
/// Susie が渡す第2引数は使用しない。
/// </remarks>
template<typename Char>
static int SupportsPath(const Char* filename)
{
    try {
        return HavePluginSettings() && RegisteredFormat(HostPath(filename)) != DocumentFormat::Unsupported ? 1 : 0;
    } catch (...) {
        return 0;
    }
}

/// <summary>
/// ANSI のファイル名で対応拡張子を判定する。
/// </summary>
extern "C" int WINAPI IsSupported(LPCSTR filename, const void*)
{
    return SupportsPath(filename);
}

/// <summary>
/// UTF-16 のファイル名で対応拡張子を判定する。
/// </summary>
extern "C" int WINAPI IsSupportedW(LPCWSTR filename, const void*)
{
    return SupportsPath(filename);
}

/// <summary>
/// ホストからの書庫の要求を検証し、ページ一覧を返す。
/// </summary>
/// <param name="source">元ファイルのパスまたはメモリー入力のポインター。</param>
/// <param name="offset">ディスク入力ではゼロ。メモリー入力ではバイト数。</param>
/// <param name="flags">Susie のフラグ。ディスク入力またはメモリー入力を指定する。</param>
/// <param name="result">書庫一覧を格納した移動可能メモリのハンドルを受け取る。</param>
/// <returns>
/// 成功時は Success、未対応の入力形式や読み込み失敗などの場合は対応する Susie エラーコード。
/// </returns>
template<typename Char>
static int ReadArchiveInfo(const Char* source, LONG_PTR offset, UINT flags, HLOCAL* result)
{
    if (!result) return Unsupported;
    *result = NULL;
    const UINT input = flags & 7;
    if (input > 1 || (input == 0 && offset != 0)) return Unsupported;
    try {
        return ArchiveInfo(source, offset, input == 1, result);
    } catch (const std::bad_alloc&) {
        return OutOfMemory;
    } catch (...) {
        return InternalError;
    }
}

/// <summary>
/// 書庫を開き、ANSI の項目一覧を返す。
/// </summary>
extern "C" int WINAPI GetArchiveInfo(LPCSTR source, LONG_PTR offset, UINT flags, HLOCAL* result)
{
    return ReadArchiveInfo(source, offset, flags, result);
}

/// <summary>
/// 書庫を開き、UTF-16 の項目一覧を返す。
/// </summary>
extern "C" int WINAPI GetArchiveInfoW(LPCWSTR source, LONG_PTR offset, UINT flags, HLOCAL* result)
{
    return ReadArchiveInfo(source, offset, flags, result);
}

/// <summary>
/// 文書に対応する仮想 BMP のメタデータを、その名前から取得する。
/// </summary>
/// <param name="source">元ファイルのパスまたはメモリー入力のポインター。</param>
/// <param name="offset">ディスク入力ではゼロまたはページ番号。メモリー入力ではバイト数。</param>
/// <param name="filename">仮想 BMP の項目名。</param>
/// <param name="flags">Susie の入力形式と照合方法を指定するフラグ。</param>
/// <param name="info">項目情報の格納先。</param>
/// <returns>
/// 成功時は Success、失敗時は対応する Susie エラーコード。
/// </returns>
template<typename Char>
static int ReadFileInfo(const Char* source, LONG_PTR offset, const Char* filename, UINT flags, ArchiveEntry<Char>* info)
{
    if ((flags & 7) > 1 || !filename || !info) return Unsupported;
    try {
        return LookupFile(source, offset, filename, flags, info);
    } catch (const std::bad_alloc&) {
        return OutOfMemory;
    } catch (...) {
        return InternalError;
    }
}

/// <summary>
/// ANSI の項目名でページを照合し、ANSI の項目情報を返す。
/// </summary>
extern "C" int WINAPI GetFileInfo(LPCSTR source, LONG_PTR offset, LPCSTR filename, UINT flags, FileInfo* info)
{
#ifndef _WIN64
    if ((flags & 7) == 0 && offset != 0) return Unsupported;
#endif
    return ReadFileInfo(source, offset, filename, flags, info);
}

/// <summary>
/// UTF-16 の項目名でページを照合し、UTF-16 の項目情報を返す。
/// </summary>
extern "C" int WINAPI GetFileInfoW(LPCWSTR source, LONG_PTR offset, LPCWSTR filename, UINT flags, FileInfoW* info)
{
    return ReadFileInfo(source, offset, filename, flags, info);
}

/// <summary>
/// Susie の入力形式と出力形式を検証してからページを展開する。
/// </summary>
/// <param name="source">元ファイルのパスまたはメモリー入力のポインター。</param>
/// <param name="position">ディスク入力ではページ番号。メモリー入力では渡された範囲のバイト数。</param>
/// <param name="destination">メモリーハンドルの格納先、または出力先の NUL 終端ディレクトリ名。</param>
/// <param name="flags">Susie のフラグ。入力形式と出力形式を指定する。</param>
/// <param name="progress">進捗コールバック。不要な場合は NULL。</param>
/// <param name="data">進捗コールバックに渡すホストの値。</param>
/// <returns>
/// 成功時は Success、中断時は Cancelled、失敗時は対応する Susie エラーコード。
/// </returns>
template<typename Char>
static int GetPage(const Char* source, LONG_PTR position, Char* destination, UINT flags,
                   ProgressCallback progress, LONG_PTR data)
{
    const UINT mode = flags & 0x0707;
    const UINT input = mode & 7;
    const UINT output = mode & 0x0700;
    if (!destination || input > 1 ||
        (output != 0 && output != 0x0100 && mode != 0x0700)) return Unsupported;
    try {
        if (mode == 0x0700) {
            if (!HavePluginSettings()) return OutOfMemory;
            AcquireSRWLockShared(&pluginSettingsLock);
            const bool strict = pluginSettings.strictGetFileDestination;
            ReleaseSRWLockShared(&pluginSettingsLock);
            if (strict) return Unsupported;
        }
        return ExtractPage(source, position, input == 1, destination, output != 0, progress, data);
    } catch (const std::bad_alloc&) {
        return OutOfMemory;
    } catch (...) {
        return InternalError;
    }
}

/// <summary>
/// ANSI の API でページをメモリーまたはディスクに展開する。
/// </summary>
extern "C" int WINAPI GetFile(LPCSTR source, LONG_PTR position, LPSTR destination,
                              UINT flags, ProgressCallback progress, LONG_PTR data)
{
    return GetPage(source, position, destination, flags, progress, data);
}

/// <summary>
/// Unicode の API でページをメモリーまたはディスクに展開する。
/// </summary>
extern "C" int WINAPI GetFileW(LPCWSTR source, LONG_PTR position, LPWSTR destination,
                               UINT flags, ProgressCallback progress, LONG_PTR data)
{
    return GetPage(source, position, destination, flags, progress, data);
}

/// <summary>
/// SPI のバージョン情報または設定ダイアログを表示する。
/// </summary>
/// <param name="parent">ホストの親ウィンドウ。</param>
/// <param name="function">Susie の機能コード。0 はバージョン情報、1 は設定。</param>
/// <returns>
/// 表示できた場合は Success、表示に失敗した場合は対応するエラー。未実装の機能は -1。
/// </returns>
extern "C" int WINAPI ConfigurationDlg(HWND parent, int function)
{
    try {
        if (function == 1) return ShowConfiguration(parent);
        if (function != 0) return -1;
        const std::wstring text = VersionText(L"\r\n");
        if (text.empty()) return -1;
        const INT_PTR result = DialogBoxParamW(moduleHandle, MAKEINTRESOURCEW(IDD_AXTXT_ABOUT), parent,
                                               AboutDialog, reinterpret_cast<LPARAM>(text.c_str()));
        return result == Success ? Success : InternalError;
    } catch (const std::bad_alloc&) {
        return OutOfMemory;
    } catch (...) {
        return InternalError;
    }
}
