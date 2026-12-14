#include "configuration.h"
#include "resource.h"
#include <winver.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <new>
#include <limits>

namespace {

using namespace axtxt;

/// <summary>
/// 仮想 BMP ごとにホストへ返す x86 Susie ABI の構造体。
/// </summary>
struct FileInfo {
    char method[8];
    DWORD position;
    DWORD compressedSize;
    DWORD fileSize;
    DWORD timestamp;
    char path[200];
    char filename[200];
    DWORD crc;
};

static_assert(sizeof(void*) == 4, "AXTXT uses the x86 Susie ABI.");
static_assert(sizeof(FileInfo) == 428 && offsetof(FileInfo, filename) == 224,
              "Unexpected Susie fileInfo layout.");

/// <summary>
/// ホストがゼロ以外を返した場合は処理を中断する。
/// </summary>
typedef int (WINAPI *ProgressCallback)(int current, int total, long data);

/// <summary>
/// この SPI のモジュールハンドル。実際のファイル名から SPI の INI のパスを決める。
/// </summary>
HMODULE moduleHandle;
/// <summary>
/// SPI を読み込んだ後、設定画面や公開 API が最初に参照するときに拡張子一覧を初期化する。
/// </summary>
INIT_ONCE registrationOnce = INIT_ONCE_STATIC_INIT;
/// <summary>
/// GetPluginInfo が返し、IsSupported が参照する拡張子一覧。
/// </summary>
std::vector<std::wstring> registeredExtensions;
/// <summary>
/// 設定保存による拡張子一覧の更新と、公開 API からの参照を排他する。
/// </summary>
SRWLOCK registrationLock = SRWLOCK_INIT;
/// <summary>
/// 同じ SPI の設定ダイアログを同時に複数開かないようにする。
/// </summary>
SRWLOCK settingsDialogLock = SRWLOCK_INIT;
/// <summary>
/// cachedPath と cachedDocument へのアクセスを保護する。
/// </summary>
SRWLOCK cacheLock = SRWLOCK_INIT;
/// <summary>
/// 直近にキャッシュした書庫を特定する絶対パス。
/// </summary>
std::wstring cachedPath;
/// <summary>
/// 文字コード変換済みの本文、Markdown の表示ブロック、ページ境界を呼び出し間で保持する。
/// </summary>
std::shared_ptr<const Document> cachedDocument;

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
/// SPI の INI から拡張子一覧を初期化する。組み込みの既定は TXT とする。
/// </summary>
/// <returns>
/// 初期化が完了した場合は TRUE、例外が発生した場合は FALSE。
/// </returns>
/// <remarks>
/// InitOnceExecuteOnce のコールバック引数は使用しない。
/// </remarks>
BOOL CALLBACK LoadRegistration(PINIT_ONCE, PVOID, PVOID*)
{
    try {
        std::vector<std::wstring> extensions = { L"txt", L"md" };
        ReadRegisteredExtensions(IniPath(), extensions);
        registeredExtensions.swap(extensions);
        return TRUE;
    } catch (...) {
        return FALSE;
    }
}

/// <summary>
/// 拡張子一覧にアクセスする前に、一度だけ行う登録処理の完了を待つ。
/// </summary>
/// <returns>
/// 登録済みの拡張子一覧を利用できる場合は true。
/// </returns>
bool HaveRegistration()
{
    return InitOnceExecuteOnce(&registrationOnce, LoadRegistration, NULL, NULL) != FALSE;
}

/// <summary>
/// 初期化済みの拡張子一覧で、文書のパスが対象かを確認する。
/// </summary>
/// <param name="path">判定する文書のパス。</param>
/// <returns>
/// 拡張子が登録済みの場合は true。
/// </returns>
bool IsRegisteredPath(const std::wstring& path)
{
    AcquireSRWLockShared(&registrationLock);
    const std::unique_ptr<SRWLOCK, decltype(&ReleaseSRWLockShared)> lock(&registrationLock, ReleaseSRWLockShared);
    return SupportsExtension(registeredExtensions, path);
}

/// <summary>
/// SPI の設定画面を開き、保存した拡張子一覧を次の公開 API 呼び出しに反映する。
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
    if (!HaveRegistration()) return OutOfMemory;
    std::vector<std::wstring> extensions;
    const Result status = EditSpiConfiguration(moduleHandle, parent, IniPath(), extensions);
    if (status == Success && !extensions.empty()) {
        AcquireSRWLockExclusive(&registrationLock);
        registeredExtensions.swap(extensions);
        ReleaseSRWLockExclusive(&registrationLock);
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
/// 終端の NUL を除いた、コピーしたバイト数。
/// </returns>
int CopyInfo(const char* text, LPSTR buffer, int capacity)
{
    const int length = static_cast<int>(strlen(text));
    const int count = length < capacity ? length : capacity - 1;
    memcpy(buffer, text, count);
    buffer[count] = '\0';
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
int CopyInfo(const std::wstring& text, LPSTR buffer, int capacity)
{
    const int bytes = WideCharToMultiByte(CP_ACP, 0, text.c_str(), -1, NULL, 0, NULL, NULL);
    if (bytes <= 1) return 0;
    std::vector<char> ansi(bytes);
    if (!WideCharToMultiByte(CP_ACP, 0, text.c_str(), -1, ansi.data(), bytes, NULL, NULL)) return 0;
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
/// Windows のファイル時刻を、Susie の書庫項目に格納する秒単位の値に変換する。
/// </summary>
/// <param name="lastWrite">元ファイルの Windows 更新日時。</param>
/// <returns>
/// Unix エポックからの秒数。DWORD の範囲外の場合はゼロ。
/// </returns>
DWORD ArchiveTimestamp(const FILETIME& lastWrite)
{
    // Windows と Unix の基準時刻の差を 100 ナノ秒単位で表した値。
    const ULONGLONG unixEpoch = 116444736000000000ULL;
    const ULONGLONG ticksPerSecond = 10000000ULL;
    ULARGE_INTEGER ticks;
    ticks.LowPart = lastWrite.dwLowDateTime;
    ticks.HighPart = lastWrite.dwHighDateTime;
    if (ticks.QuadPart < unixEpoch) return 0;
    const ULONGLONG seconds = (ticks.QuadPart - unixEpoch) / ticksPerSecond;
    return seconds <= MAXDWORD ? static_cast<DWORD>(seconds) : 0;
}

/// <summary>
/// 生成する BMP 1枚分の固定長メタデータを設定する。
/// </summary>
/// <param name="info">項目情報の格納先。</param>
/// <param name="position">1 始まりのページ番号。</param>
/// <param name="document">ページのサイズと更新日時を持つ文書。</param>
void DescribePage(FileInfo& info, DWORD position, const Document& document)
{
    ZeroMemory(&info, sizeof(info));
    strcpy_s(info.method, "stored");
    info.position = position;
    info.compressedSize = info.fileSize = BitmapSize(document.settings);
    info.timestamp = document.timestamp;
    PageName(info.filename, position);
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
    if (!HaveRegistration()) return OutOfMemory;
    if (!IsRegisteredPath(path)) return Unsupported;
    // 個別ページの要求ではキャッシュを使い、新たな書庫一覧の要求では本文と設定を読み直す。
    if (!reload) {
        AcquireSRWLockShared(&cacheLock);
        if (cachedDocument && Equal(cachedPath, path)) result = cachedDocument;
        ReleaseSRWLockShared(&cacheLock);
        if (result) return Success;
    }

    // 他の呼び出しが既存の文書データを使い続けられるよう、差し替え用のデータはロックの外で作る。
    std::shared_ptr<Document> document = std::make_shared<Document>();
    Result status = ReadDocumentSettings(IniPath(), path, document->settings);
    if (status != Success) return status;
    {
        std::vector<char> bytes;
        bool missing;
        FILETIME lastWrite = {};
        status = ReadBytes(path, bytes, missing, &lastWrite);
        if (status != Success) return status;
        if (!DecodeText(bytes, document->settings.encoding, document->settings.priority, document->text)) return InvalidData;
        document->timestamp = ArchiveTimestamp(lastWrite);
    }
    if (Equal(path.substr(path.find_last_of(L'.')), L".md")) {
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
    cachedDocument = document;
    ReleaseSRWLockExclusive(&cacheLock);
    result = document;
    return Success;
}

/// <summary>
/// 仮想書庫の項目配列を、末尾にゼロの終端項目を付けて返す。
/// </summary>
/// <param name="source">元ファイルの NUL 終端 ANSI パス。</param>
/// <param name="result">書庫一覧を格納した移動可能メモリのハンドルを受け取る。</param>
/// <returns>
/// 成功時は Success、文書を開けない場合や領域を確保できない場合は対応するエラー。
/// </returns>
int ArchiveInfo(LPCSTR source, HLOCAL* result)
{
    std::shared_ptr<const Document> document;
    const Result status = OpenDocument(FullPath(AnsiPath(source)), true, document);
    if (status != Success) return status;
    // 最後の境界は EOF を示す位置であり、ページには含めない。
    const size_t count = document->boundaries.size() - 1;
    if (count >= (std::numeric_limits<size_t>::max)() / sizeof(FileInfo)) return OutOfMemory;
    LocalBuffer memory((count + 1) * sizeof(FileInfo));
    FileInfo* entries = static_cast<FileInfo*>(memory.Data());
    if (!entries) return OutOfMemory;
    for (size_t page = 0; page < count; ++page)
        DescribePage(entries[page], static_cast<DWORD>(page + 1), *document);
    *result = memory.Release();
    return Success;
}

/// <summary>
/// 書庫内の正式な項目名を照合し、Susie のメタデータを設定する。
/// </summary>
/// <param name="source">元ファイルの NUL 終端 ANSI パス。</param>
/// <param name="filename">照合する仮想 BMP の項目名。</param>
/// <param name="flags">Susie のフラグ。0x80 が立っていれば大文字・小文字を無視する。</param>
/// <param name="info">項目情報の格納先。</param>
/// <returns>
/// 成功時は Success、項目名が不正またはページが範囲外の場合は InvalidData。文書を開けない場合は対応するエラー。
/// </returns>
int LookupFile(LPCSTR source, LPCSTR filename, UINT flags, FileInfo* info)
{
    // ページ番号を読み取る前に、接頭辞に続く文字が存在することを確認する。
    if (strlen(filename) < 5) return InvalidData;
    char* suffix;
    const unsigned long number = strtoul(filename + 4, &suffix, 10);
    if (number == 0 || suffix == filename + 4) return InvalidData;
    char expected[200] = {};
    // 数値変換だけでは余分な文字を受理し得るため、項目名を正式な表記と比較する。
    if (!PageName(expected, number)) return InvalidData;
    if (((flags & 0x80) ? _stricmp(filename, expected) : strcmp(filename, expected)) != 0)
        return InvalidData;

    std::shared_ptr<const Document> document;
    const Result status = OpenDocument(FullPath(AnsiPath(source)), false, document);
    if (status != Success) return status;
    if (number >= document->boundaries.size()) return InvalidData;
    DescribePage(*info, number, *document);
    return Success;
}

/// <summary>
/// 要求されたページだけを描画し、移動可能なメモリ上の BMP を返す。
/// </summary>
/// <param name="source">元ファイルの NUL 終端 ANSI パス。</param>
/// <param name="position">1 始まりのページ番号。</param>
/// <param name="output">BMP を格納した移動可能メモリのハンドルを受け取る。</param>
/// <param name="progress">進捗コールバック。不要な場合は NULL。</param>
/// <param name="data">進捗コールバックに渡すホストの値。</param>
/// <returns>
/// 成功時は Success、コールバックが中断を要求した場合は Cancelled、その他の失敗時は対応するエラー。
/// </returns>
int ExtractPage(LPCSTR source, long position, HLOCAL* output, ProgressCallback progress, long data)
{
    if (position < 1) return InvalidData;
    if (progress && progress(0, 1, data)) return Cancelled;
    std::shared_ptr<const Document> document;
    Result status = OpenDocument(FullPath(AnsiPath(source)), false, document);
    if (status != Success) return status;
    if (static_cast<size_t>(position) >= document->boundaries.size()) return InvalidData;
    LocalBuffer bitmap(BitmapSize(document->settings));
    if (!bitmap.Data()) return OutOfMemory;
    status = RenderPage(*document, position - 1, static_cast<BYTE*>(bitmap.Data()));
    if (status != Success) return status;
    // ホストに所有権を渡す前に、最後の進捗通知で中断が指定されていないか確認する。
    if (progress && progress(1, 1, data)) return Cancelled;
    *output = bitmap.Release();
    return Success;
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
/// 終端の NUL を除いて格納したバイト数。情報がない場合や引数が不正な場合はゼロ。
/// </returns>
extern "C" int WINAPI GetPluginInfo(int index, LPSTR buffer, int capacity)
{
    if (!buffer || capacity <= 0 || index < 0) return 0;
    if (index == 0) return CopyInfo("00AM", buffer, capacity);
    try {
        if (index == 1) return CopyInfo(VersionText(L" "), buffer, capacity);
        if (!HaveRegistration()) return 0;
        AcquireSRWLockShared(&registrationLock);
        const std::unique_ptr<SRWLOCK, decltype(&ReleaseSRWLockShared)> lock(&registrationLock, ReleaseSRWLockShared);
        const size_t extension = static_cast<size_t>((index - 2) / 2);
        if (extension >= registeredExtensions.size()) return 0;
        if (index % 2) return CopyInfo(LoadSpiString(moduleHandle, IDS_AXTXT_TEXT_DOCUMENT), buffer, capacity);
        const std::wstring& suffix = registeredExtensions[extension];
        const std::string pattern = "*." + std::string(suffix.begin(), suffix.end());
        return CopyInfo(pattern.c_str(), buffer, capacity);
    } catch (...) {
        return 0;
    }
}

/// <summary>
/// ホストが対応形式を調べるときは、本文を読み込まずに拡張子だけで判定する。
/// </summary>
/// <param name="filename">判定するファイルの NUL 終端 ANSI パス。</param>
/// <returns>
/// 拡張子が登録済みなら 1、それ以外はゼロ。
/// </returns>
/// <remarks>
/// Susie が渡す第2引数は使用しない。
/// </remarks>
extern "C" int WINAPI IsSupported(LPCSTR filename, DWORD)
{
    try {
        return HaveRegistration() && IsRegisteredPath(AnsiPath(filename)) ? 1 : 0;
    } catch (...) {
        return 0;
    }
}

/// <summary>
/// ホストからのディスク書庫の要求を検証し、ページ一覧を返す。
/// </summary>
/// <param name="source">元ファイルの NUL 終端 ANSI パス。</param>
/// <param name="offset">ファイルの読み込み開始位置。ゼロを指定する。</param>
/// <param name="flags">Susie のフラグ。ディスク入力を指定する。</param>
/// <param name="result">書庫一覧を格納した移動可能メモリのハンドルを受け取る。</param>
/// <returns>
/// 成功時は Success、未対応の入力形式や読み込み失敗などの場合は対応する Susie エラーコード。
/// </returns>
extern "C" int WINAPI GetArchiveInfo(LPCSTR source, long offset, UINT flags, HLOCAL* result)
{
    if (!result) return Unsupported;
    *result = NULL;
    if ((flags & 7) != 0 || offset != 0) return Unsupported;
    try {
        return ArchiveInfo(source, result);
    } catch (const std::bad_alloc&) {
        return OutOfMemory;
    } catch (...) {
        return InternalError;
    }
}

/// <summary>
/// ディスク上の文書に対応する仮想 BMP のメタデータを、その名前から取得する。
/// </summary>
/// <param name="source">元ファイルの NUL 終端 ANSI パス。</param>
/// <param name="offset">ファイルの読み込み開始位置。ゼロを指定する。</param>
/// <param name="filename">仮想 BMP の項目名。</param>
/// <param name="flags">Susie の入力形式と照合方法を指定するフラグ。</param>
/// <param name="info">項目情報の格納先。</param>
/// <returns>
/// 成功時は Success、失敗時は対応する Susie エラーコード。
/// </returns>
extern "C" int WINAPI GetFileInfo(LPCSTR source, long offset, LPCSTR filename, UINT flags, FileInfo* info)
{
    if ((flags & 7) != 0 || offset != 0 || !filename || !info) return Unsupported;
    try {
        return LookupFile(source, filename, flags, info);
    } catch (const std::bad_alloc&) {
        return OutOfMemory;
    } catch (...) {
        return InternalError;
    }
}

/// <summary>
/// ディスクから読み込み、メモリに画像を返す Susie の要求を処理する。C++ の例外はホストに渡さない。
/// </summary>
/// <param name="source">元ファイルの NUL 終端 ANSI パス。</param>
/// <param name="position">1 始まりのページ番号。</param>
/// <param name="destination">BMP を格納した移動可能メモリのハンドルを受け取るアドレス。</param>
/// <param name="flags">Susie のフラグ。ディスク入力とメモリ出力を指定する。</param>
/// <param name="progress">進捗コールバック。不要な場合は NULL。</param>
/// <param name="data">進捗コールバックに渡すホストの値。</param>
/// <returns>
/// 成功時は Success、中断時は Cancelled、失敗時は対応する Susie エラーコード。
/// </returns>
extern "C" int WINAPI GetFile(LPCSTR source, long position, LPSTR destination,
                              UINT flags, ProgressCallback progress, long data)
{
    if ((flags & 0x0707) != 0x0100 || !destination) return Unsupported;
    HLOCAL* output = reinterpret_cast<HLOCAL*>(destination);
    *output = NULL;
    try {
        return ExtractPage(source, position, output, progress, data);
    } catch (const std::bad_alloc&) {
        return OutOfMemory;
    } catch (...) {
        return InternalError;
    }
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
