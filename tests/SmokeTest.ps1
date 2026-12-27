# プラグインと同じアーキテクチャのプロセスから Susie API を呼び出す。
param(
    [ValidateSet('x86', 'x64')]
    [string]$Architecture = 'x86',
    [string]$PluginPath
)

$ErrorActionPreference = 'Stop'
if (!$PluginPath) {
    $extension = if ($Architecture -eq 'x64') { 'sph' } else { 'spi' }
    $PluginPath = Join-Path (Split-Path -Parent $PSScriptRoot) "bin\$Architecture\axtxt.$extension"
}
$plugin = (Resolve-Path -LiteralPath $PluginPath).Path

if ($Architecture -eq 'x86' -and [IntPtr]::Size -ne 4) {
    $system = 'SysWOW64'
} elseif ($Architecture -eq 'x64' -and [IntPtr]::Size -ne 8) {
    $system = 'Sysnative'
} else {
    $system = $null
}
if ($system) {
    $powershell = Join-Path $env:WINDIR "$system\WindowsPowerShell\v1.0\powershell.exe"
    & $powershell -NoProfile -File $PSCommandPath -Architecture $Architecture -PluginPath $plugin
    exit $LASTEXITCODE
}

$code = @'
using System;
using System.Drawing;
using System.IO;
using System.Runtime.InteropServices;
using System.Text;

// 実行中のプロセスの Susie ABI で AXTXT を呼び出すスモークテスト。
public static class AxtxtSmoke
{
    // リソースと GetPluginInfo が返すバージョンの期待値。
    const string ExpectedVersion = "1.6.0.0";

    // SPI を改名して読み込み、SPI と同名の INI を参照することも確認する。
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    static extern IntPtr LoadLibrary(string path);
    // 装飾の付いていない Susie の公開関数名を正確に解決する。
    [DllImport("kernel32.dll", ExactSpelling = true)]
    static extern IntPtr GetProcAddress(IntPtr module, string name);
    // 一時コピーを削除できるよう、SPI をアンロードする。
    [DllImport("kernel32.dll")] static extern bool FreeLibrary(IntPtr module);
    // 出力された HLOCAL の内容を調べるため、ポインターを取得する。
    [DllImport("kernel32.dll")] static extern IntPtr LocalLock(IntPtr handle);
    // テストが一時的に取得したロックを解除する。
    [DllImport("kernel32.dll")] static extern bool LocalUnlock(IntPtr handle);
    // ホストが読み終えた Susie の出力を解放する。
    [DllImport("kernel32.dll")] static extern IntPtr LocalFree(IntPtr handle);

    // 書庫タイプと対応拡張子を問い合わせるためのシグネチャ。
    [UnmanagedFunctionPointer(CallingConvention.StdCall, CharSet = CharSet.Ansi)]
    delegate int PluginInfo(int index, StringBuilder buffer, int capacity);
    // ホストがファイルの対応形式を調べるためのシグネチャ。
    [UnmanagedFunctionPointer(CallingConvention.StdCall, CharSet = CharSet.Ansi)]
    delegate int Supported(string path, IntPtr input);
    // 仮想書庫の項目一覧を取得するためのシグネチャ。
    [UnmanagedFunctionPointer(CallingConvention.StdCall, CharSet = CharSet.Ansi)]
    delegate int ArchiveInfo(string path, IntPtr offset, uint flags, out IntPtr handle);
    // ファイル名で仮想書庫の項目を探すためのシグネチャ。
    [UnmanagedFunctionPointer(CallingConvention.StdCall, CharSet = CharSet.Ansi)]
    delegate int FileInfo(string path, IntPtr offset, string name, uint flags, IntPtr info);
    // ディスク入力とメモリ出力で1ページを取得するためのシグネチャ。
    [UnmanagedFunctionPointer(CallingConvention.StdCall, CharSet = CharSet.Ansi)]
    delegate int Extract(string path, IntPtr position, out IntPtr handle, uint flags, IntPtr callback, IntPtr data);
    // ディスク出力では同じ公開関数に出力先の ANSI ディレクトリ名を渡す。
    [UnmanagedFunctionPointer(CallingConvention.StdCall, CharSet = CharSet.Ansi)]
    delegate int ExtractToDisk(string path, IntPtr position, string directory, uint flags, IntPtr callback, IntPtr data);

    [DllImport("kernel32.dll")] static extern uint GetACP();
    [DllImport("kernel32.dll")] static extern UIntPtr LocalSize(IntPtr handle);

    // W 版は UTF-16 の文字列と、W 版の項目構造体または HLOCAL を使う。
    [UnmanagedFunctionPointer(CallingConvention.StdCall, CharSet = CharSet.Unicode)]
    delegate int PluginInfoW(int index, StringBuilder buffer, int capacity);
    [UnmanagedFunctionPointer(CallingConvention.StdCall, CharSet = CharSet.Unicode)]
    delegate int SupportedW(string path, IntPtr input);
    [UnmanagedFunctionPointer(CallingConvention.StdCall, CharSet = CharSet.Unicode)]
    delegate int ArchiveInfoW(string path, IntPtr offset, uint flags, out IntPtr handle);
    [UnmanagedFunctionPointer(CallingConvention.StdCall, CharSet = CharSet.Unicode)]
    delegate int FileInfoW(string path, IntPtr offset, string name, uint flags, IntPtr info);
    [UnmanagedFunctionPointer(CallingConvention.StdCall, CharSet = CharSet.Unicode)]
    delegate int ExtractW(string path, IntPtr position, out IntPtr handle, uint flags, IntPtr callback, IntPtr data);
    [UnmanagedFunctionPointer(CallingConvention.StdCall, CharSet = CharSet.Unicode)]
    delegate int ExtractToDiskW(string path, IntPtr position, string directory, uint flags, IntPtr callback, IntPtr data);

    // メモリー入力の本文は A/W ともにバイト列のポインターを渡す。
    [UnmanagedFunctionPointer(CallingConvention.StdCall)]
    delegate int ArchiveInfoPointer(IntPtr input, IntPtr length, uint flags, out IntPtr handle);
    [UnmanagedFunctionPointer(CallingConvention.StdCall, CharSet = CharSet.Ansi)]
    delegate int FileInfoPointer(IntPtr input, IntPtr length, string name, uint flags, IntPtr info);
    [UnmanagedFunctionPointer(CallingConvention.StdCall, CharSet = CharSet.Unicode)]
    delegate int FileInfoPointerW(IntPtr input, IntPtr length, string name, uint flags, IntPtr info);
    [UnmanagedFunctionPointer(CallingConvention.StdCall)]
    delegate int ExtractPointer(IntPtr input, IntPtr length, out IntPtr handle, uint flags, IntPtr callback, IntPtr data);
    [UnmanagedFunctionPointer(CallingConvention.StdCall, CharSet = CharSet.Ansi)]
    delegate int ExtractPointerToDisk(IntPtr input, IntPtr length, string directory, uint flags, IntPtr callback, IntPtr data);
    [UnmanagedFunctionPointer(CallingConvention.StdCall, CharSet = CharSet.Unicode)]
    delegate int ExtractPointerToDiskW(IntPtr input, IntPtr length, string directory, uint flags, IntPtr callback, IntPtr data);

    [UnmanagedFunctionPointer(CallingConvention.StdCall)]
    delegate int Configure(IntPtr parent, int function);

    // Susie の仕様にある ANSI fileInfo のサイズと各フィールドのバイトオフセット。
    static readonly bool Is64Bit = IntPtr.Size == 8;
    static readonly int EntrySize = Is64Bit ? 448 : 428;
    const int PositionOffset = 8;
    static readonly int CompressedSizeOffset = Is64Bit ? 16 : 12;
    static readonly int FileSizeOffset = Is64Bit ? 24 : 16;
    static readonly int TimestampOffset = Is64Bit ? 32 : 20;
    static readonly int FileNameOffset = Is64Bit ? 240 : 224;

    static long ReadArchiveNumber(IntPtr entry, int offset)
    {
        return Is64Bit ? Marshal.ReadInt64(entry, offset) : (uint)Marshal.ReadInt32(entry, offset);
    }
    // テスト用 INI で指定するページの幅。
    const int Width = 192;
    // テスト用 INI で指定するページの高さ。
    const int Height = 128;
    // 1行のバイト数。埋め合わせが不要になる幅を選んでいる。
    const int Stride = Width * 3;
    // テスト用ページ1枚分の BMP の期待サイズ。
    const int BitmapSize = 54 + Stride * Height;
    // テスト用に設定した RGB の背景色を ARGB で表した値。
    const int Background = unchecked((int)0xfff0e8d9);
    // 既定で BOM を付けずにテスト用ファイルを書き込むための UTF-8 エンコーディング。
    static readonly Encoding Utf8 = new UTF8Encoding(false);
    // 書庫タイプと拡張子パターンを返す公開関数。
    static PluginInfo info;
    // 設定したファイル名を認識する公開関数。
    static Supported supported;
    // 仮想書庫の一覧を返す公開関数。
    static ArchiveInfo archive;
    // 項目名から仮想ページを検索する公開関数。
    static FileInfo fileInfo;
    // 描画した BMP 1枚分のバイト列を返す公開関数。
    static Extract extract;

    // 期待した条件を満たさなければ、状況が分かる例外を投げる。
    static void Check(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }

    // 公開関数名を指定し、対応するデリゲートで呼べるようにする。
    static Delegate Bind(IntPtr module, string name, Type type)
    {
        IntPtr pointer = GetProcAddress(module, name);
        Check(pointer != IntPtr.Zero, "Missing export " + name);
        return Marshal.GetDelegateForFunctionPointer(pointer, type);
    }

    // 返されたメタデータの文字列と文字数の両方を比較する。
    static void PluginText(int index, string expected)
    {
        var buffer = new StringBuilder(80);
        Check(info(index, buffer, buffer.Capacity) == expected.Length &&
              buffer.ToString() == expected, "GetPluginInfo index " + index);
    }

    // 1 始まりのページ番号から、期待する正式な項目名を作る。
    static string PageName(int number)
    {
        return String.Format("page{0:D6}.bmp", number);
    }

    // 項目のメタデータ、必要なら更新日時、終端項目を検証し、ページ数を返す。
    static int List(string path, long? timestamp = null)
    {
        IntPtr handle;
        int status = archive(path, IntPtr.Zero, 0, out handle);
        Check(status == 0 && handle != IntPtr.Zero, "Archive unreadable: " + Path.GetFileName(path) + " (" + status + ")");
        try
        {
            IntPtr entries = LocalLock(handle);
            Check(entries != IntPtr.Zero, "Could not lock archive list");
            try
            {
                for (int index = 0; index < 500; ++index)
                {
                    IntPtr entry = IntPtr.Add(entries, index * EntrySize);
                    if (Marshal.ReadByte(entry) == 0) return index;
                    Check(ReadArchiveNumber(entry, PositionOffset) == index + 1 &&
                          ReadArchiveNumber(entry, CompressedSizeOffset) == BitmapSize &&
                          ReadArchiveNumber(entry, FileSizeOffset) == BitmapSize &&
                          Marshal.PtrToStringAnsi(IntPtr.Add(entry, FileNameOffset)) == PageName(index + 1),
                          "Invalid page metadata");
                    if (timestamp.HasValue)
                        Check(ReadArchiveNumber(entry, TimestampOffset) == timestamp.Value, "Incorrect page timestamp");
                }
                throw new InvalidOperationException("Missing archive list terminator");
            }
            finally { LocalUnlock(handle); }
        }
        finally { LocalFree(handle); }
    }

    // BMP を取得してヘッダー、寸法、指定した背景色を確認する。
    static byte[] Page(string path, int number, int expectedBackground = Background)
    {
        IntPtr handle;
        int status = extract(path, new IntPtr(number), out handle, 0x100, IntPtr.Zero, IntPtr.Zero);
        Check(status == 0 && handle != IntPtr.Zero, "GetFile failed: " + path + " (" + status + ")");
        var bytes = new byte[BitmapSize];
        try
        {
            IntPtr data = LocalLock(handle);
            Check(data != IntPtr.Zero, "Could not lock page");
            try { Marshal.Copy(data, bytes, 0, bytes.Length); }
            finally { LocalUnlock(handle); }
        }
        finally { LocalFree(handle); }

        Check(bytes[0] == 'B' && bytes[1] == 'M' &&
              BitConverter.ToInt32(bytes, 2) == BitmapSize &&
              BitConverter.ToInt16(bytes, 28) == 24, "Invalid BMP header");
        using (var stream = new MemoryStream(bytes))
        using (var bitmap = new Bitmap(stream))
        {
            Check(bitmap.Width == Width && bitmap.Height == Height, "Incorrect BMP dimensions");
            Check(bitmap.GetPixel(0, 0).ToArgb() == expectedBackground, "Incorrect background color");
        }
        return bytes;
    }

    // 背景色と異なるピクセルがあるかを調べる。
    static bool HasInk(byte[] bitmap)
    {
        for (int offset = 54; offset < bitmap.Length; offset += 3)
            if (bitmap[offset] != 0xd9 || bitmap[offset + 1] != 0xe8 || bitmap[offset + 2] != 0xf0)
                return true;
        return false;
    }

    // 十分に彩度が高いピクセルを、カラーグリフが描画された手掛かりにする。
    static bool HasColorGlyph(byte[] bitmap)
    {
        for (int offset = 54; offset < bitmap.Length; offset += 3)
        {
            int blue = bitmap[offset], green = bitmap[offset + 1], red = bitmap[offset + 2];
            if (red > blue + 40 || blue > red + 40 || green > red + 40) return true;
        }
        return false;
    }

    // ページ外周の余白に背景色のピクセルだけが含まれることを確認する。
    static void VerifyMargins(byte[] bitmap)
    {
        for (int y = 0; y < Height; ++y)
        for (int x = 0; x < Width; ++x)
        {
            if (x >= 8 && x < Width - 8 && y >= 8 && y < Height - 8) continue;
            int pixel = 54 + y * Stride + x * 3;
            Check(bitmap[pixel] == 0xd9 && bitmap[pixel + 1] == 0xe8 && bitmap[pixel + 2] == 0xf0,
                  "Text in the page margin");
        }
    }

    // 比較用の2つの BMP がバイト単位で一致することを確認する。
    static void SamePage(byte[] expected, byte[] actual, string label)
    {
        for (int offset = 0; offset < expected.Length; ++offset)
            Check(expected[offset] == actual[offset], label + " differs from its reference");
    }

    // 指定の文字コードと、必要なら BOM を使ってテスト用本文を作る。
    static string Write(string directory, string name, string text, Encoding encoding, bool bom)
    {
        string path = Path.Combine(directory, name);
        using (var file = File.Create(path))
        {
            byte[] prefix = bom ? encoding.GetPreamble() : new byte[0];
            byte[] bytes = encoding.GetBytes(text);
            file.Write(prefix, 0, prefix.Length);
            file.Write(bytes, 0, bytes.Length);
        }
        return path;
    }

    // テスト用本文が1ページになることを確認し、その BMP を返す。
    static byte[] SinglePage(string path, int expectedBackground = Background)
    {
        Check(List(path) == 1, "Expected one page: " + path);
        return Page(path, 1, expectedBackground);
    }

    // テスト用 INI が一時的に共有違反で開けない場合だけ、書き込みを再試行する。
    static void WriteConfiguration(string path, string text)
    {
        const int SharingViolation = unchecked((int)0x80070020);
        for (int attempt = 0; ; ++attempt)
        {
            try
            {
                File.WriteAllText(path, text, Utf8);
                return;
            }
            catch (IOException error)
            {
                if (error.HResult != SharingViolation || attempt >= 4) throw;
                System.Threading.Thread.Sleep(50);
            }
        }
    }

    // テストで共通して使うページ寸法を指定した SPI の INI を書き込む。
    static void Configuration(string directory, string fonts, string priority, string rendering = "",
                              string pluginOptions = "", string namedSections = "")
    {
        WriteConfiguration(Path.Combine(directory, "renamed.ini"),
             "[Plugin]\nPlainTextExtensions=.TXT, *.log\nMarkdownExtensions=md\nHtmlExtensions=html,htm,xmarkup\nFolderIniExtension=.rules-test\nFileIniExtension=.document-test\n" +
             pluginOptions + "[Document]\n" + rendering + "EncodingPriority=" + priority +
             "\nFontFamily=" + fonts + "\nFontSize=18\nLineSpacing=6\nTextColor=#202020\nBackgroundColor=#F0E8D9\n" +
             "Width=192\nHeight=128\nMarginLeft=8\nMarginTop=8\nMarginRight=8\nMarginBottom=8\n" + namedSections);
    }

    // BMP の上から下へ数えた座標で RGB を読む。
    static int PixelRgb(byte[] bitmap, int x, int y)
    {
        int offset = 54 + (Height - 1 - y) * Stride + x * 3;
        return (bitmap[offset + 2] << 16) | (bitmap[offset + 1] << 8) | bitmap[offset];
    }

    // 見出しの罫線が本文幅の両端に届く行を調べる。
    static bool HasHeadingRule(byte[] bitmap)
    {
        const int background = Background & 0xffffff;
        for (int y = 8; y < Height - 8; ++y)
        {
            int color = PixelRgb(bitmap, 8, y);
            if (color != background && color == PixelRgb(bitmap, Width - 9, y)) return true;
        }
        return false;
    }

    // 背景と異なる画素がある最後の行を返す。
    static int LastInkRow(byte[] bitmap)
    {
        const int background = Background & 0xffffff;
        for (int y = Height - 9; y >= 8; --y)
            for (int x = 8; x < Width - 8; ++x)
                if (PixelRgb(bitmap, x, y) != background) return y;
        return -1;
    }

    // 指定色の領域とコードの文字の間に余白があるか調べるため、画素の外接矩形を得る。
    static Rectangle PixelBounds(byte[] bitmap, Func<int, bool> matches)
    {
        int left = Width, right = 0, top = Height, bottom = 0;
        for (int y = 8; y < Height - 8; ++y)
            for (int x = 8; x < Width - 8; ++x)
                if (matches(PixelRgb(bitmap, x, y)))
                {
                    left = Math.Min(left, x);
                    top = Math.Min(top, y);
                    right = Math.Max(right, x + 1);
                    bottom = Math.Max(bottom, y + 1);
                }
        return right > left ? Rectangle.FromLTRB(left, top, right, bottom) : Rectangle.Empty;
    }

    // Markdown の罫線、コード背景、空行、行間を BMP の画素から検証する。
    static void VerifyMarkdownDesign(string directory, byte[] heading)
    {
        byte[] second = SinglePage(Write(directory, "heading2.md", "## Heading", Utf8, false));
        byte[] third = SinglePage(Write(directory, "heading3.md", "### Heading", Utf8, false));
        Check(HasHeadingRule(heading) && HasHeadingRule(second) && !HasHeadingRule(third),
              "Heading rule does not span the content width or appears under H3");
        VerifyMargins(heading);
        VerifyMargins(second);

        const int expectedShade = 0xf6f8fa;
        int white = Color.White.ToArgb();
        string whiteBlock = Write(directory, "white-block.md", "~~~\ncode\n~~~", Utf8, false);
        string whiteInline = Write(directory, "white-inline.md", "\u0060code\u0060", Utf8, false);
        Write(directory, "white-block.md.document-test", "[Document]\nBackgroundColor=#FFFFFF\nTextColor=#000000\n", Utf8, false);
        Write(directory, "white-inline.md.document-test", "[Document]\nBackgroundColor=#FFFFFF\nTextColor=#000000\n", Utf8, false);
        Check(PixelRgb(SinglePage(whiteBlock, white), 8, 8) == expectedShade &&
              !PixelBounds(SinglePage(whiteInline, white), color => color == expectedShade).IsEmpty,
              "White Markdown pages must use #F6F8FA behind both kinds of code");

        byte[] codeBlock = SinglePage(Write(directory, "code-design.md", "~~~\ng_y_p_q\n~~~", Utf8, false));
        int shade = PixelRgb(codeBlock, 8, 8);
        Check(shade != (Background & 0xffffff), "Code block background is missing");
        Func<int, bool> darkInk = color => color < 0x808080;
        Func<int, bool> codeShade = color => color == shade;
        Rectangle blockInk = PixelBounds(codeBlock, darkInk);
        Rectangle blockShade = PixelBounds(codeBlock, codeShade);
        Check(!blockInk.IsEmpty && blockInk.Left - blockShade.Left >= 15 &&
              blockInk.Top - blockShade.Top >= 10 && blockShade.Bottom - blockInk.Bottom >= 10,
              "Code block padding is too small");

        foreach (string sample in new[] { "g_y_p_q", "_" })
        {
            byte[] code = SinglePage(Write(directory, "padding-" + sample + ".md",
                "\u0060" + sample + "\u0060", Utf8, false));
            Rectangle glyphs = PixelBounds(code, darkInk);
            Rectangle background = PixelBounds(code, codeShade);
            Check(!glyphs.IsEmpty && glyphs.Left - background.Left >= 2 && background.Right - glyphs.Right >= 2 &&
                  glyphs.Top - background.Top >= 2 && background.Bottom - glyphs.Bottom >= 2,
                  "Inline code background lacks padding around " + sample);
        }

        string wrappedCode = " \u0060" + new string('m', 34) + "\u0060";
        string inlinePath = Write(directory, "inline-design.md", wrappedCode, Utf8, false);
        byte[] inline = SinglePage(inlinePath);
        int shadedLines = 0;
        bool previous = false;
        for (int y = 8; y < Height - 8; ++y)
        {
            bool shaded = false;
            for (int x = 8; x < Width - 12; ++x)
                if (PixelRgb(inline, x, y) == shade && PixelRgb(inline, x + 3, y) == shade)
                    shaded = true;
            if (shaded && !previous) ++shadedLines;
            previous = shaded;
        }
        Check(shadedLines >= 2, "Wrapped inline code lacks its background on multiple lines");
        Write(directory, "inline-design.md.document-test", "[Document]\nLineSpacing=27\n", Utf8, false);
        SamePage(inline, SinglePage(inlinePath), "Markdown used the INI line spacing");

        string oneBlankPath = Write(directory, "one-blank.md", "First\n\nLast", Utf8, false);
        string twoBlanksPath = Write(directory, "two-blanks.md", "First\n\n\nLast", Utf8, false);
        // フォントの行高にかかわらず、比較する4行が固定サイズの画像に収まるようにする。
        Write(directory, "one-blank.md.document-test", "[Document]\nFontSize=12\n", Utf8, false);
        Write(directory, "two-blanks.md.document-test", "[Document]\nFontSize=12\n", Utf8, false);
        Check(LastInkRow(SinglePage(twoBlanksPath)) >= LastInkRow(SinglePage(oneBlankPath)) + 10,
              "Additional Markdown blank line was lost");
    }


    // 記号や番号の左端と、入れ子の階層ごとの字下げ幅を確認する。
    static void VerifyMarkdownListIndent(string directory)
    {
        const int expected = 8 + (int)(1.75 * 18);
        foreach (string marker in new[] { "-", "9.", "10." })
        {
            byte[] bitmap = SinglePage(Write(directory, "marker-" + marker + ".md", marker + "\n", Utf8, false));
            int first = Width;
            for (int y = 8; y < Height - 8; ++y)
                for (int x = 8; x < first; ++x)
                    if (PixelRgb(bitmap, x, y) != (Background & 0xffffff)) first = x;
            Check(first >= expected && first < expected + 9, "Markdown list marker is not indented: " + marker);
        }

        // 狭いテストページでも全階層の字下げ幅がそろう。
        byte[] nested = SinglePage(Write(directory, "nested-markers.md", "- m\n  - m\n    - m\n", Utf8, false));
        var positions = new System.Collections.Generic.List<int>();
        int itemLeft = Width;
        for (int y = 8; y < Height - 8; ++y)
        {
            int row = 8;
            while (row < Width - 8 && PixelRgb(nested, row, y) == (Background & 0xffffff)) ++row;
            if (row < Width - 8) itemLeft = Math.Min(itemLeft, row);
            else if (itemLeft < Width)
            {
                positions.Add(itemLeft);
                itemLeft = Width;
            }
        }
        if (itemLeft < Width) positions.Add(itemLeft);
        Check(positions.Count == 3 && positions[1] > positions[0] &&
              Math.Abs(positions[2] - 2 * positions[1] + positions[0]) <= 1,
              "Nested Markdown list markers do not use equal indent steps");
    }

    // 注意枠の縦線、リンク色、チェック欄の寸法を BMP の画素で確認する。
    static void VerifyGitHubMarkdownDetails(string directory)
    {
        const int background = Background & 0xffffff;
        string alertPath = Write(directory, "alert-rail.md", "> [!NOTE]\n> Text\n> - one\n> - two\n", Utf8, false);
        Write(directory, "alert-rail.md.document-test", "[Document]\nFontSize=14\n", Utf8, false);
        byte[] alert = SinglePage(alertPath);
        var railRows = new System.Collections.Generic.List<int>();
        for (int y = 8; y < Height - 8; ++y)
            for (int x = 8; x < 13; ++x)
                if (PixelRgb(alert, x, y) != background)
                {
                    railRows.Add(y);
                    break;
                }
        Check(railRows.Count > 40 && railRows[railRows.Count - 1] - railRows[0] + 1 == railRows.Count,
              "Admonition rail is interrupted between the title, text or list items");

        Func<int, bool> blue = color => (color & 0xff) > ((color >> 16) & 0xff) + 40 &&
                                       (color & 0xff) > ((color >> 8) & 0xff) + 25;
        string[] links = { "[label](https://example.com)", "https://example.com", "a@example.com" };
        for (int i = 0; i < links.Length; ++i)
        {
            byte[] image = SinglePage(Write(directory, "blue-link-" + i + ".md", links[i], Utf8, false));
            Check(!PixelBounds(image, blue).IsEmpty, "Link does not have blue pixels: " + links[i]);
        }
        string darkPath = Write(directory, "dark-blue-link.md", links[0], Utf8, false);
        Write(directory, "dark-blue-link.md.document-test",
              "[Document]\nBackgroundColor=#202020\nTextColor=#FFFFFF\n", Utf8, false);
        byte[] dark = SinglePage(darkPath, unchecked((int)0xff202020));
        Check(!PixelBounds(dark, color => blue(color) && ((color >> 8) & 0xff) > 130).IsEmpty,
              "Dark Markdown page does not have a lighter link color");
        byte[] plain = SinglePage(Write(directory, "plain-link.md", "`https://example.com`", Utf8, false));
        Check(PixelBounds(plain, blue).IsEmpty, "Inline code was colored as a link");

        byte[] uncheckedTask = SinglePage(Write(directory, "unchecked-task.md", "- [ ] item", Utf8, false));
        byte[] checkedTask = SinglePage(Write(directory, "checked-task.md", "- [x] item", Utf8, false));
        int left = Width, top = Height, right = 0, bottom = 0;
        for (int y = 8; y < Height - 8; ++y)
            for (int x = 8; x < Width / 3; ++x)
                if (PixelRgb(uncheckedTask, x, y) != background)
                {
                    left = Math.Min(left, x);
                    top = Math.Min(top, y);
                    right = Math.Max(right, x);
                    bottom = Math.Max(bottom, y);
                }
        Check(right > left && bottom > top, "Unchecked task box is missing");
        bool hasCheck = false;
        for (int y = 8; y < Height - 8; ++y)
            for (int x = 8; x < Width - 8; ++x)
                if (PixelRgb(uncheckedTask, x, y) != PixelRgb(checkedTask, x, y))
                {
                    Check(x > left && x < right && y > top && y < bottom,
                          "Checked and unchecked tasks differ outside the checkbox");
                    hasCheck = true;
                }
        Check(hasCheck, "Checked task has no checkmark");
    }

    // 相対パスで読み込んだ画像の画素と、読めない場合の代替テキストを確認する。
    static void VerifyMarkdownImages(string directory)
    {
        string nested = Directory.CreateDirectory(Path.Combine(directory, "nested")).FullName;
        string image = Path.Combine(directory, "photo space.png");
        using (var bitmap = new Bitmap(20, 14))
        {
            for (int y = 0; y < 14; ++y)
                for (int x = 0; x < 10; ++x)
                    bitmap.SetPixel(x, y, Color.Magenta);
            bitmap.Save(image, System.Drawing.Imaging.ImageFormat.Png);
        }
        const int magenta = 0xff00ff;
        byte[] page = SinglePage(Write(nested, "image.md", "Before ![alt](./../photo%20space.png) after", Utf8, false));
        Rectangle shape = PixelBounds(page, color => color == magenta);
        Check(shape.Width == 10 && shape.Height == 14 && shape.Left > 8,
              "Relative Markdown image did not render inline at its original size: " + shape);
        Check(PixelRgb(page, shape.Left + 12, shape.Top + 4) == (Background & 0xffffff),
              "Transparent Markdown image pixels did not show the page background");
        byte[] table = SinglePage(Write(nested, "image-table.md",
            "|Image|\n|---:|\n|![alt][photo]|\n\n[photo]: <../photo space.png>\n", Utf8, false));
        Check(PixelBounds(table, color => color == magenta).Width == 10,
              "Reference-style Markdown image did not render in a table");

        using (var tall = new Bitmap(60, 500))
        {
            using (var graphics = Graphics.FromImage(tall)) graphics.Clear(Color.Magenta);
            tall.Save(Path.Combine(directory, "tall.png"), System.Drawing.Imaging.ImageFormat.Png);
        }
        string across = Write(nested, "image-pages.md", "Before\n\n![](../tall.png)\n\nAfter\n", Utf8, false);
        int pages = List(across), imagePages = 0;
        for (int i = 1; i <= pages; ++i)
        {
            byte[] imagePage = Page(across, i);
            VerifyMargins(imagePage);
            if (!PixelBounds(imagePage, color => color == magenta).IsEmpty) ++imagePages;
        }
        Check(pages > 1 && imagePages == 1, "Tall Markdown image was lost or split between pages");

        byte[] expected = SinglePage(Write(nested, "image-alt.md", "Before Alternative after", Utf8, false));
        Write(directory, "corrupt.png", "Not an image", Utf8, false);
        string[] invalid = { "../missing.png", "../corrupt.png", "../", ".", "NUL.png",
                             "..%2fphoto%20space.png", "../photo%20space.png%3Astream",
                             "https://example.com/image.png", image.Replace('\\', '/') };
        for (int i = 0; i < invalid.Length; ++i)
        {
            string markdown = "Before ![Alternative](<" + invalid[i] + ">) after";
            SamePage(expected, SinglePage(Write(nested, "image-fallback-" + i + ".md", markdown, Utf8, false)),
                     "Markdown image fallback for " + invalid[i]);
        }
        Check(!File.Exists(Path.Combine(directory, "missing.png")), "Image fallback created the missing file");
    }

    // HTML の印刷スタイル、ローカル参照、文字コードと各ページの BMP を確認する。
    static void VerifyHtml(string directory)
    {
        const int green = 0x008000, magenta = 0xff00ff, blue = 0x0000ff, cyan = 0x00ffff;
        string root = Directory.CreateDirectory(Path.Combine(directory, "html")).FullName;
        string css = Directory.CreateDirectory(Path.Combine(root, "styles")).FullName;
        Write(css, "main.css", "@import 'nested/print.css'; @import 'main.css';" +
             "@media screen { #print { background: #f00; } }", Utf8, false);
        string nested = Directory.CreateDirectory(Path.Combine(css, "nested")).FullName;
        Write(nested, "print.css", "@media print { #print { background: #008000; } }" +
             "#texture { background: url(../../photo%20space.png) no-repeat; }", Utf8, true);
        Write(root, "rejected.css", "#blocked { background: #00ffff; }", Utf8, false);
        using (var image = new Bitmap(20, 14))
        {
            using (var graphics = Graphics.FromImage(image)) graphics.Clear(Color.Magenta);
            image.Save(Path.Combine(root, "photo space.png"), System.Drawing.Imaging.ImageFormat.Png);
        }

        Check(supported("chapter.HTML", IntPtr.Zero) == 1 && supported("chapter.HTM", IntPtr.Zero) == 1,
              "HTML extensions not advertised");
        const string intro = "<!doctype html><html><head><meta charset='utf-8'>" +
             "<link rel='stylesheet' href='styles/main.css'>" +
             "<link rel='stylesheet' href='styles%2f../rejected.css'>" +
             "<style>#print,#blocked,#texture { width:20px;height:14px }" +
             "@media screen { #screen { background:#00ffff } }" +
             "@media print { #screen { display:none } }</style></head><body>";
        var content = new StringBuilder(intro + "<div id='print'></div><div id='blocked'></div>" +
             "<div id='texture'></div><div id='screen'>Screen only</div>" +
             "<img src='photo%20space.png'><p>日本語の見出し</p>");
        for (int i = 0; i < 18; ++i) content.Append("<p>行の折り返しと改ページを確認します。</p>");
        content.Append("<div style='width:20px;height:14px;background:#00f'></div></body></html>");
        string path = Write(root, "chapter.HTM", content.ToString(), Utf8, false);
        int pages = List(path);
        Check(pages > 2, "HTML did not produce multiple pages");
        byte[] first = Page(path, 1);
        Check(PixelBounds(first, color => color == green).Height == 14, "Print CSS or nested @import was not applied");
        Check(PixelBounds(first, color => color == magenta).Height >= 28,
              "HTML did not draw both the relative img and the imported CSS background");
        Check(PixelBounds(first, color => color == cyan).IsEmpty, "Screen or rejected CSS was applied");
        Check(!PixelBounds(Page(path, pages), color => color == blue).IsEmpty, "HTML lost the end of the document");
        for (int i = 1; i <= pages; ++i) VerifyMargins(Page(path, i));
        SamePage(first, Page(path, 1), "HTML extraction in arbitrary page order");
        string alias = Write(root, "chapter.xmarkup", content.ToString(), Utf8, false);
        Check(List(alias) == pages, "Configured HTML extension was not recognized as HTML");
        SamePage(first, Page(alias, 1), "Configured HTML extension");

        // 背景画像と文字の範囲が重なっても、文字の上下を別ページに分けない。
        const string glyphs = "<p style='margin:0;color:blue;font:42px Consolas'>&#x2588;&#x2588;</p>";
        Func<int, bool> blueInk = color => (color & 0xff) >= 128 && (color & 0xffff00) <= 0x505000 &&
                                            (color & 0xff00) <= 0x5000;
        byte[] reference = SinglePage(Write(root, "line-reference.html", glyphs, Utf8, false));
        string boundary = Write(root, "line-at-page-break.html",
            "<div style='position:absolute;top:5px;left:0;width:20px;height:105px;" +
            "background:url(photo%20space.png) no-repeat;background-size:20px 105px'></div>" +
            "<div style='height:93px'></div>" + glyphs, Utf8, false);
        Check(List(boundary) == 2, "HTML line at a page boundary did not move onto the next page");
        Check(PixelBounds(Page(boundary, 1), blueInk).IsEmpty, "Top of the HTML line remained on the first page");
        Rectangle glyphBounds = PixelBounds(Page(boundary, 2), blueInk);
        Rectangle expectedGlyphs = PixelBounds(reference, blueInk);
        Check(!expectedGlyphs.IsEmpty && glyphBounds.Width == expectedGlyphs.Width &&
              Math.Abs(glyphBounds.Height - expectedGlyphs.Height) <= 1, "The HTML line was cropped at the page boundary");

        byte[] sized = SinglePage(Write(root, "image-dimensions.html",
            "<div style='width:40px'><img src='photo%20space.png' width='80' height='64'></div>", Utf8, false));
        Rectangle dimensions = PixelBounds(sized, color => color == magenta);
        Check(dimensions.Width == 80 && dimensions.Height == 64, "HTML image was resized by a narrow wrapper: " + dimensions);

        byte[] flex = SinglePage(Write(root, "image-flex.html",
            "<div style='display:flex;width:40px'><img src='photo%20space.png' width='80' height='64'></div>", Utf8, false));
        Rectangle flexDimensions = PixelBounds(flex, color => color == magenta);
        Check(flexDimensions.Width == 80 && flexDimensions.Height == 64, "A flex layout shrank the specified image: " + flexDimensions);

        string taller = Write(root, "image-taller-than-page.html",
            "<img style='display:block' src='photo%20space.png' width='20' height='140'>", Utf8, false);
        Check(List(taller) == 2, "HTML image height was restricted to the page height");
        Rectangle tallTop = PixelBounds(Page(taller, 1), color => color == magenta);
        Rectangle tallBottom = PixelBounds(Page(taller, 2), color => color == magenta);
        Check(tallTop.Width == 20 && tallBottom.Width == 20 && tallTop.Height + tallBottom.Height == 140,
              "HTML image did not keep its full height across pages");

        using (var image = new Bitmap(20, 180))
        {
            using (var graphics = Graphics.FromImage(image)) graphics.Clear(Color.Magenta);
            image.Save(Path.Combine(root, "original-size.png"), System.Drawing.Imaging.ImageFormat.Png);
        }
        string intrinsic = Write(root, "image-intrinsic-size.html",
            "<img style='display:block' src='original-size.png'>", Utf8, false);
        Check(List(intrinsic) == 2, "HTML image's decoded dimensions overrode its intrinsic size");
        Rectangle naturalTop = PixelBounds(Page(intrinsic, 1), color => color == magenta);
        Rectangle naturalBottom = PixelBounds(Page(intrinsic, 2), color => color == magenta);
        Check(naturalTop.Width == 20 && naturalBottom.Width == 20 && naturalTop.Height + naturalBottom.Height == 180,
              "HTML image did not use its original dimensions");

        const string japanese = "<p>日本語、漢字、ひらがな。</p>";
        byte[] utf8 = SinglePage(Write(root, "utf8.html", "<meta charset=utf-8>" + japanese, Utf8, false));
        byte[] cp932 = SinglePage(Write(root, "cp932.html", "<meta charset=shift_jis>" + japanese,
                                      Encoding.GetEncoding(932), false));
        SamePage(utf8, cp932, "HTML meta charset");
        byte[] fallback = SinglePage(Write(root, "alt.html", "<span>代替文字</span>", Utf8, false));
        SamePage(fallback, SinglePage(Write(root, "invalid-source.html",
             "<img src='photo%20space.png%3Astream' alt='代替文字'>", Utf8, false)), "HTML image alternate text");
    }

    // INI ごとの相対参照、CSS の優先順位、再読み込みと読めない CSS の省略を確認する。
    static void VerifyConfiguredHtmlStylesheets(string directory)
    {
        string ini = Path.Combine(directory, "renamed.ini");
        string original = File.ReadAllText(ini, Utf8);
        string cssRoot = Directory.CreateDirectory(Path.Combine(directory, "injected-css")).FullName;
        string nested = Directory.CreateDirectory(Path.Combine(cssRoot, "nested")).FullName;
        string docs = Directory.CreateDirectory(Path.Combine(directory, "injection-docs")).FullName;
        string local = Directory.CreateDirectory(Path.Combine(docs, "local")).FullName;
        Write(cssRoot, "default.css", "@import 'nested/print.css'; #author {background:#ff0000}", Utf8, false);
        Write(nested, "print.css", "@media screen {#initial {background:#ff0000}}" +
             "@media print {#initial {background:#008000} #asset {background:url('../dot%20map.png') no-repeat}}",
             Utf8, false);
        using (var bitmap = new Bitmap(8, 8))
        {
            using (var graphics = Graphics.FromImage(bitmap)) graphics.Clear(Color.Magenta);
            bitmap.Save(Path.Combine(cssRoot, "dot map.png"), System.Drawing.Imaging.ImageFormat.Png);
        }
        Write(cssRoot, "override.css", "@import 'nested/override.css'; .inline {background:#ff0000}" +
             ".specific, .important {background:#ff0000}", Utf8, false);
        Write(nested, "override.css", "@media print {.last {background:#0080ff}}", Utf8, false);
        Write(local, "default.css", "#initial {background:#800080}", Utf8, false);
        Write(local, "invalid.css", "\u00ff", Encoding.GetEncoding(1252), false);

        try
        {
            WriteConfiguration(ini, original + "\n[Document:inject*.html]\n" +
                "HtmlDefaultStylesheet=injected-css/default.css\nHtmlOverrideStylesheet=injected-css/override.css\n");
            const string html = "<!doctype html><style>div{width:20px;height:12px}" +
                ".author {background:#00ffff} .last {background:#ff8000} #specific {background:#004080}" +
                ".important {background:#804000 !important}</style>" +
                "<div id='initial'></div><div id='author' class='author'></div><div class='last'></div>" +
                "<div class='inline' style='background:#ffff00'></div><div id='specific' class='specific'></div>" +
                "<div id='asset'></div><div class='important'></div>";
            string path = Write(docs, "inject-all.html", html, Utf8, false);
            byte[] both = SinglePage(path);
            Check(!PixelBounds(both, rgb => rgb == 0x008000).IsEmpty, "Default print CSS or nested import missing");
            Check(!PixelBounds(both, rgb => rgb == 0x00ffff).IsEmpty, "HTML author CSS did not override initial CSS");
            Check(!PixelBounds(both, rgb => rgb == 0x0080ff).IsEmpty, "Last CSS did not override an equal selector");
            Check(!PixelBounds(both, rgb => rgb == 0x004080).IsEmpty &&
                  !PixelBounds(both, rgb => rgb == 0xffff00).IsEmpty &&
                  !PixelBounds(both, rgb => rgb == 0x804000).IsEmpty &&
                   PixelBounds(both, rgb => rgb == 0xff0000).IsEmpty, "Injected CSS broke the author cascade");
            Check(PixelBounds(both, rgb => rgb == 0xff00ff).Width == 8, "Injected CSS image resolved from the wrong folder");

            Write(nested, "override.css", "@media print {.last {background:#408000}}", Utf8, false);
            Check(!PixelBounds(SinglePage(path), rgb => rgb == 0x408000).IsEmpty, "Reopening HTML kept stale CSS");

            WriteConfiguration(Path.Combine(docs, ".rules-test"), "[Document]\nHtmlDefaultStylesheet=local/default.css\n");
            WriteConfiguration(path + ".document-test", "[Document]\nHtmlOverrideStylesheet=\n");
            byte[] selective = SinglePage(path);
            Check(!PixelBounds(selective, rgb => rgb == 0x800080).IsEmpty &&
                  !PixelBounds(selective, rgb => rgb == 0xff8000).IsEmpty &&
                   PixelBounds(selective, rgb => rgb == 0x408000).IsEmpty,
                   "Folder INI origin or the explicit empty override was lost");

            WriteConfiguration(path + ".document-test", "[Document]\nHtmlOverrideStylesheet=local/not-found.css\n");
            SamePage(selective, SinglePage(path), "Missing configured override CSS");
            WriteConfiguration(path + ".document-test", "[Document]\nHtmlOverrideStylesheet=local/invalid.css\n");
            SamePage(selective, SinglePage(path), "Invalid UTF-8 in configured override CSS");

            WriteConfiguration(path + ".document-test", "[Document]\nHtmlDefaultStylesheet=local/not-found.css\n");
            byte[] overrideOnly = SinglePage(path);
            Check(!PixelBounds(overrideOnly, rgb => rgb == 0x408000).IsEmpty &&
                  !PixelBounds(overrideOnly, rgb => rgb == 0x00ffff).IsEmpty &&
                   PixelBounds(overrideOnly, rgb => rgb == 0x800080).IsEmpty,
                   "Missing configured default CSS affected override or author styles");

            string text = Write(docs, "text.txt", "Plain text", Utf8, false);
            WriteConfiguration(text + ".document-test", "[Document]\nHtmlOverrideStylesheet=local/not-found.css\n");
            Check(HasInk(SinglePage(text)), "HTML CSS settings affected plain text");
        }
        finally { WriteConfiguration(ini, original); }
    }

    // Markdown の書式、エンコーディング、改ページを公開書庫 API から検証する。
    static void VerifyMarkdown(string directory)
    {
        const string title = "\u65e5\u672c\u8a9e";
        byte[] heading = SinglePage(Write(directory, "heading.MD", "# " + title, Utf8, true));
        byte[] setext = SinglePage(Write(directory, "setext.md", title + "\n====\n", Utf8, true));
        SamePage(heading, setext, "equivalent Markdown headings");
        byte[] plain = SinglePage(Write(directory, "heading.txt", "# " + title, Utf8, true));
        Check(HasInk(heading) && !System.Linq.Enumerable.SequenceEqual(heading, plain),
              "Markdown and plain-text headings rendered identically");
        VerifyMarkdownDesign(directory, heading);
        VerifyMarkdownListIndent(directory);
        VerifyGitHubMarkdownDetails(directory);
        VerifyMarkdownImages(directory);

        string cp932 = Write(directory, "heading-cp932.md", "# " + title, Encoding.GetEncoding(932), false);
        Write(directory, "heading-cp932.md.document-test", "[Document]\nEncoding=CP932\n", Utf8, false);
        SamePage(heading, SinglePage(cp932), "CP932 Markdown");

        var text = new StringBuilder("# Markdown \U0001F4D6\n\n> **Bold** and *italic*\n\n3. First\n4. Second\n\n~~~text\n");
        for (int i = 1; i <= 21; ++i) text.AppendLine("Code line " + i);
        text.AppendLine("~~~");
        string multiple = Write(directory, "multiple.md", text.ToString(), Utf8, true);
        int pages = List(multiple);
        Check(pages > 2, "Markdown code block did not span multiple pages");
        for (int i = 1; i <= pages; ++i)
        {
            byte[] bitmap = Page(multiple, i);
            Check(HasInk(bitmap), "Markdown page is blank");
            VerifyMargins(bitmap);
        }
        Check(HasColorGlyph(Page(multiple, 1)), "Markdown heading lost its color emoji");
        Check(!HasInk(SinglePage(Write(directory, "empty.md", "", Utf8, false))), "Empty Markdown page contains ink");
    }


    // 文字コード、優先順、隠し INI の指定を変えても、期待する本文が描画されることを確認する。
    static void VerifyEncodings(string directory)
    {
        const string text = "\u65e5\u672c\u8a9e\u306e\u6587\u7ae0\u3067\u3059\u3002\u3072\u3089\u304c\u306a\u3068\u6f22\u5b57\u3002";
        byte[] reference = SinglePage(Write(directory, "reference.txt", text, Utf8, false));
        Check(HasInk(reference), "Reference page is blank");
        var samples = new[] { new UTF8Encoding(true), new UnicodeEncoding(false, true),
            new UnicodeEncoding(true, true), Encoding.GetEncoding(932), Encoding.GetEncoding(51932),
            Encoding.GetEncoding(50220) };
        foreach (Encoding encoding in samples)
        {
            string prefix = encoding.CodePage.ToString();
            SamePage(reference, SinglePage(Write(directory, prefix + ".log", text, encoding, true)), prefix);
            if (encoding.CodePage == 1200 || encoding.CodePage == 1201)
                SamePage(reference, SinglePage(Write(directory, prefix + "-nobom.log", text, encoding, false)),
                         prefix + " without BOM");
        }


        const string han = "\u65e5\u672c\u8a9e\u65b0\u805e\u8cc7\u6599\u56fd\u969b\u6771\u4eac\u4eac\u90fd";
        byte[] hanReference = SinglePage(Write(directory, "han-reference.txt", han, new UTF8Encoding(true), true));
        foreach (bool bigEndian in new[] { false, true })
        {
            Encoding utf16 = new UnicodeEncoding(bigEndian, false);
            SamePage(hanReference, SinglePage(Write(directory, "han-" + utf16.CodePage + ".txt", han, utf16, false)),
                     "Han-only UTF-16 without BOM (" + utf16.CodePage + ")");
        }

        const string halfKana = "\u65e5\u672c\u8a9e\u3068\uff76\uff85";
        byte[] kanaReference = SinglePage(Write(directory, "kana-reference.txt", halfKana, Utf8, false));
        foreach (int page in new[] { 50221, 50222 })
            SamePage(kanaReference, SinglePage(Write(directory, page + ".txt", halfKana,
                Encoding.GetEncoding(page), false)), page.ToString());

        string rules = Write(directory, ".rules-test", "[Document:report1.LOG]\nEncoding=UTF-16LE\n[Document:report?.log]\nEncoding=EUC-JP\n[Document:*.log]\nEncoding=CP932\n", Utf8, true);
        File.SetAttributes(rules, FileAttributes.Hidden);
        SamePage(reference, SinglePage(Write(directory, "report1.log", text, Encoding.Unicode, false)), "hidden rules with exact match");
        SamePage(reference, SinglePage(Write(directory, "report2.log", text, Encoding.GetEncoding(51932), false)), "question wildcard");
        SamePage(reference, SinglePage(Write(directory, "report12.log", text, Encoding.GetEncoding(932), false)), "star wildcard");
        File.SetAttributes(rules, FileAttributes.Normal);
        File.Delete(rules);

        string ambiguous = Path.Combine(directory, "ambiguous.txt");
        byte[] input = { 0xe0, 0xa1 };
        File.WriteAllBytes(ambiguous, input);
        string cp932 = Encoding.GetEncoding(932).GetString(input);
        string eucJp = Encoding.GetEncoding(51932).GetString(input);
        Check(cp932 != eucJp, "Invalid encoding-priority fixture");
        byte[] euc = SinglePage(Write(directory, "euc-reference.txt", eucJp, Utf8, true));
        byte[] cp = SinglePage(Write(directory, "cp-reference.txt", cp932, Utf8, true));
        SamePage(euc, SinglePage(ambiguous), "EUC-JP priority");
        Configuration(directory, "AXTXT Font That Does Not Exist, Yu Gothic, Meiryo", "CP932,EUC-JP");
        SamePage(cp, SinglePage(ambiguous), "CP932 priority after reopening");
    }

    // 改ページ、更新日時、余白、Windows のフォントフォールバックを確認する。
    static void VerifyLayout(string directory)
    {
        Configuration(directory, "Consolas", "UTF-8,CP932,EUC-JP");
        string plain = Write(directory, "plain.txt", "one\ntwo", Utf8, false);
        byte[] twoLines = SinglePage(plain);
        SamePage(twoLines, SinglePage(Write(directory, "newline.txt", "one\r\ntwo\r", Utf8, false)), "newline normalization");
        Check(!HasInk(SinglePage(Write(directory, "empty.txt", "", Utf8, false))), "Empty file has ink");

        var longLine = new StringBuilder();
        for (int i = 0; i < 64; ++i) longLine.Append("WIDE ");
        string multipage = Write(directory, "multi.txt", longLine.ToString(), Utf8, false);
        var modified = new DateTime(2024, 3, 4, 5, 6, 7, DateTimeKind.Utc);
        File.SetLastWriteTimeUtc(multipage, modified);
        long timestamp = (long)(modified - new DateTime(1970, 1, 1, 0, 0, 0, DateTimeKind.Utc)).TotalSeconds;
        int count = List(multipage, timestamp);
        Check(count > 2, "Wrapping a long text did not make multiple pages");
        IntPtr details = Marshal.AllocHGlobal(EntrySize);
        try
        {
            Check(fileInfo(multipage, IntPtr.Zero, PageName(count), 0, details) == 0 &&
                  ReadArchiveNumber(details, PositionOffset) == count &&
                  ReadArchiveNumber(details, TimestampOffset) == timestamp, "Incorrect final-page metadata from GetFileInfo");
            int status = fileInfo(multipage, new IntPtr(count), PageName(count), 0, details);
            Check(status == (Is64Bit ? 0 : 2), "Unexpected GetFileInfo behavior for a listed position");
            if (Is64Bit)
            {
                Check(fileInfo(multipage, new IntPtr((1L << 32) + count), PageName(count), 0, details) == 3,
                      "GetFileInfo truncated the 64-bit position");
            }
        }
        finally { Marshal.FreeHGlobal(details); }

        for (int i = count; i >= 1; --i)
        {
            byte[] page = Page(multipage, i);
            Check(HasInk(page), "Blank page in wrapped text");
            VerifyMargins(page);
        }
        byte[] kanji1 = SinglePage(Write(directory, "fallback1.txt", "\u6f22", Utf8, false));
        byte[] kanji2 = SinglePage(Write(directory, "fallback2.txt", "\u5b57", Utf8, false));
        Check(HasInk(kanji1) && HasInk(kanji2) && DifferentPage(kanji1, kanji2),
              "System fallback did not render distinct Japanese glyphs with Consolas");

        Configuration(directory, "Yu Gothic, Meiryo", "UTF-8");
        const string japanese = "\u65e5\u672c";
        byte[] textOnly = SinglePage(Write(directory, "japanese-only.txt", japanese, Utf8, false));
        byte[] mixed = SinglePage(Write(directory, "mixed.txt", japanese + " \U0001f600", Utf8, false));
        Check(HasInk(textOnly) && HasColorGlyph(mixed), "System fallback did not render the color emoji");
        // 左から40ピクセルまでの範囲には日本語の字形があり、絵文字はその右にある。
        for (int y = 0; y < Height; ++y)
        for (int x = 8; x < 40; ++x)
        {
            int pixel = 54 + y * Stride + x * 3;
            Check(textOnly[pixel] == mixed[pixel] &&
                  textOnly[pixel + 1] == mixed[pixel + 1] &&
                  textOnly[pixel + 2] == mixed[pixel + 2], "Emoji fallback changed the Japanese glyphs");
        }

        Configuration(directory, "Segoe UI Emoji", "UTF-8");
        byte[] emoji = SinglePage(Write(directory, "emoji.txt", "\U0001f600", Utf8, false));
        Check(HasColorGlyph(emoji), "Segoe UI Emoji did not render a color glyph");
    }

    // 2つの描画画像に異なるバイトがあるかを調べる。
    static bool DifferentPage(byte[] a, byte[] b)
    {
        for (int i = 0; i < a.Length; ++i)
            if (a[i] != b[i]) return true;
        return false;
    }

    // 描画設定の変更が、書庫のページ数に影響しないことを確認する。
    static void VerifyRendering(string directory)
    {
        var data = new StringBuilder();
        for (int i = 0; i < 40; ++i) data.AppendLine("Different styles of glyph edges");
        string path = Write(directory, "render.txt", data.ToString(), Utf8, false);
        const string font = "Yu Gothic, Meiryo";
        const string priority = "UTF-8";

        Configuration(directory, font, priority, "RenderingMode=Natural\nGrayscaleContrast=0\nGamma=1.8\n");
        int count = List(path);
        Check(count > 2, "Expected multiple pages in rendering fixture");
        byte[] first = Page(path, 1);
        Configuration(directory, font, priority, "RenderingMode=Natural\nGrayscaleContrast=3\nGamma=1.8\n");
        Check(List(path) == count, "Contrast changed the page count");
        byte[] stronger = Page(path, 1);
        Check(DifferentPage(first, stronger), "GrayscaleContrast had no effect");

        Configuration(directory, font, priority, "RenderingMode=Natural\nGrayscaleContrast=0\nGamma=2.4\n");
        Check(List(path) == count, "Gamma changed the page count");
        Check(DifferentPage(first, Page(path, 1)), "Gamma had no effect");

        Configuration(directory, font, priority, "RenderingMode=Natural\nEnhancedContrast=0\nClearTypeLevel=1\nGamma=1.8\n");
        Check(List(path) == count, "ClearType changed the page count");
        byte[] clearType = Page(path, 1);
        Configuration(directory, font, priority, "RenderingMode=Natural\nEnhancedContrast=4\nClearTypeLevel=1\nGamma=1.8\n");
        Check(List(path) == count && DifferentPage(clearType, Page(path, 1)), "EnhancedContrast had no effect with ClearType");
        Configuration(directory, font, priority, "RenderingMode=Natural\nEnhancedContrast=0\nClearTypeLevel=0.25\nGamma=1.8\n");
        Check(List(path) == count && DifferentPage(clearType, Page(path, 1)), "ClearTypeLevel had no effect");

        string blackPath = Write(directory, "default-black.txt", "TextColor default", Utf8, false);
        Configuration(directory, font, priority, "TextColor=#000000\n");
        byte[] black = SinglePage(blackPath);
        Configuration(directory, font, priority);
        string ini = Path.Combine(directory, "renamed.ini");
        WriteConfiguration(ini, File.ReadAllText(ini, Utf8).Replace("TextColor=#202020\n", ""));
        SamePage(black, SinglePage(blackPath), "Default text color");

        foreach (string mode in new[] { "Default", "NaturalSymmetric", "Aliased" })
        {
            Configuration(directory, font, priority, "RenderingMode=" + mode + "\nGamma=1.8\nGrayscaleContrast=0\n");
            Check(List(path) == count, mode + " changed the page count");
            byte[] rendered = Page(path, count);
            Check(HasInk(rendered), mode + " final page was blank");
            VerifyMargins(rendered);
            if (mode == "Aliased")
                Check(DifferentPage(first, Page(path, 1)), "Aliased rendering had no effect");
        }
    }

    // 省略時の標準ウェイトと、太字を指定したときの描画の違いを確認する。
    static void VerifyFontWeight(string directory)
    {
        const string font = "Consolas";
        const string priority = "UTF-8";
        string path = Write(directory, "font-weight.txt", "Text weight 400 / 700", Utf8, false);

        Configuration(directory, font, priority);
        byte[] defaultWeight = SinglePage(path);
        Configuration(directory, font, priority, "FontWeight=400\n");
        byte[] regular = SinglePage(path);
        SamePage(defaultWeight, regular, "Default font weight");

        Configuration(directory, font, priority, "FontWeight=700\n");
        byte[] bold = SinglePage(path);
        Check(HasInk(bold) && DifferentPage(regular, bold), "FontWeight had no effect");
    }

    // 階層化された文書設定で、採用する値がキーごとに決まることを確認する。
    static void VerifyConfigurationLayers(string directory)
    {
        const string font = "Yu Gothic, Meiryo";
        const string priority = "UTF-8,CP932,EUC-JP";
        const string text = "\u65e5\u672c\u8a9e\u306e\u539f\u7a3f ABC";
        string reference = Write(directory, "layer-reference.txt", text, Utf8, false);
        Configuration(directory, font, priority,
            "Encoding=Auto\nFontSize=18\nFontWeight=700\nGrayscaleContrast=3\nGamma=1.8\nRenderingMode=Natural\n");
        byte[] expected = SinglePage(reference);

        string folder = Path.Combine(directory, "nested");
        Directory.CreateDirectory(folder);
        string path = Write(folder, "chapter1.log", text, Utf8, false);
        string rules = Write(folder, ".rules-test",
            "[Plugin]\nFileIniExtension=.wrong\nPlainTextExtensions=zip\n" +
            "[Document]\nEncoding=CP932\nFontWeight=700\nGrayscaleContrast=3\nLineSpacing=9\n" +
            "[Document:chapter1.log]\nRenderingMode=Natural\n" +
            "[Document:chapter?.log]\nFontSize=18\n" +
            "[Document:chapter*.log]\nFontSize=invalid\n", Utf8, true);
        File.SetAttributes(rules, FileAttributes.Hidden);
        string sidecar = Write(folder, "chapter1.log.document-test",
            "[Document]\nEncoding=Auto\nLineSpacing=6\n" +
            "[Document:chapter1.log]\nFontWeight=1\n", Utf8, true);
        File.SetAttributes(sidecar, FileAttributes.Hidden);

        Configuration(directory, font, priority,
            "Encoding=CP932\nFontSize=16\nFontWeight=400\nGamma=2.4\n",
            namedSections: "[Document:chapter1.log]\nFontWeight=500\n" +
            "[Document:chapter*.log]\nGamma=1.8\nFontWeight=400\n");
        SamePage(expected, SinglePage(path), "Effective settings across all three INIs");
    }

    // ページの上から下へ向かう座標で、背景以外のピクセルがある範囲を求める。
    static Rectangle InkBounds(byte[] bitmap)
    {
        int left = Width, top = Height, right = 0, bottom = 0;
        for (int y = 0; y < Height; ++y)
        for (int x = 0; x < Width; ++x)
        {
            int pixel = 54 + (Height - 1 - y) * Stride + x * 3;
            if (bitmap[pixel] == 0xd9 && bitmap[pixel + 1] == 0xe8 && bitmap[pixel + 2] == 0xf0) continue;
            left = Math.Min(left, x);
            top = Math.Min(top, y);
            right = Math.Max(right, x + 1);
            bottom = Math.Max(bottom, y + 1);
        }
        return left == Width ? Rectangle.Empty : Rectangle.FromLTRB(left, top, right, bottom);
    }

    // 番号の展開、すべての配置、番号サイズと間隔の効果を検証する。
    static void VerifyPageNumbers(string directory)
    {
        const string font = "Consolas";
        const string priority = "UTF-8";
        const string footer = "PageNumberPosition=BottomRight\nPageNumberFontSize=12\nPageNumberMargin=12\n";
        var lines = new StringBuilder();
        for (int i = 1; i <= 24; ++i) lines.AppendLine("Line " + i);
        string document = Write(directory, "page-numbers.txt", lines.ToString(), Utf8, false);
        string empty = Write(directory, "page-number-only.txt", "", Utf8, false);

        Configuration(directory, font, priority, "PageNumberPosition=None\n");
        int unnumbered = List(document);
        Check(InkBounds(SinglePage(empty)).IsEmpty, "None drew a page number");

        Configuration(directory, font, priority, footer + "PageNumberFormat=Page {page} / {pages}\n");
        int numbered = List(document);
        Check(numbered > unnumbered, "Page number space was not reserved");
        byte[] first = Page(document, 1);
        byte[] last = Page(document, numbered);
        Check(DifferentPage(first, last), "Page number should change between first and last pages");
        for (int i = 1; i <= numbered; ++i) VerifyMargins(Page(document, i));

        Configuration(directory, "cOnSoLaS", priority,
            "pagenumberposition=bOtToMrIgHt\nPageNumberFontSize=12\nPageNumberMargin=12\n" +
            "PageNumberFormat=Page {PAGE} / {pAgEs}\n");
        Check(List(document) == numbered, "Case changes altered page boundaries");
        SamePage(first, Page(document, 1), "Mixed-case page number settings on the first page");
        SamePage(last, Page(document, numbered), "Mixed-case page number settings on the last page");

        Configuration(directory, font, priority, footer + "PageNumberFormat=Page 1 / " + numbered + "\n");
        Check(List(document) == numbered, "A literal format changed page boundaries");
        SamePage(first, Page(document, 1), "First page number and total");

        Configuration(directory, font, priority, footer + "PageNumberFormat=Page " + numbered + " / " + numbered + "\n");
        Check(List(document) == numbered, "A literal format changed page boundaries");
        SamePage(last, Page(document, numbered), "Last page number and total");

        Configuration(directory, font, priority, "PageNumberMargin=42\n" + footer);
        Check(List(document) > numbered, "Larger page number margin did not reduce body height");

        foreach (string position in new[] { "TopLeft", "TopCenter", "TopRight", "BottomLeft", "BottomCenter", "BottomRight" })
        {
            Configuration(directory, font, priority, "PageNumberPosition=" + position + "\nPageNumberFontSize=12\nPageNumberFormat=N\n");
            Rectangle bounds = InkBounds(SinglePage(empty));
            Check(!bounds.IsEmpty, position + " did not draw");
            if (position.StartsWith("Top")) Check(bounds.Bottom < Height / 3, "Wrong top alignment");
            else Check(bounds.Top > Height * 2 / 3, "Wrong bottom alignment");
            if (position.EndsWith("Left")) Check(bounds.Left < 15, "Wrong left alignment");
            else if (position.EndsWith("Right")) Check(bounds.Right > Width - 15, "Wrong right alignment");
            else Check(Math.Abs((bounds.Left + bounds.Right) - Width) < 8, "Wrong center alignment");
        }

        Configuration(directory, font, priority, footer + "PageNumberFormat=N\n");
        int small = InkBounds(SinglePage(empty)).Height;
        Configuration(directory, font, priority, "PageNumberFontSize=Auto\n" + footer + "PageNumberFormat=N\n");
        Check(InkBounds(SinglePage(empty)).Height > small, "The page number font size was not applied");

        Configuration(directory, font, priority, "PageNumberMargin=999\n" + footer);
        IntPtr handle;
        Check(archive(document, IntPtr.Zero, 0, out handle) == 3 && handle == IntPtr.Zero,
              "The page should be rejected if one body line cannot fit");
    }

    // Susie ABI の進捗コールバック。ホストの値はポインター幅で渡す。
    [UnmanagedFunctionPointer(CallingConvention.StdCall)]
    delegate int Progress(int current, int total, IntPtr data);

    // ソースの記述だけでなく、ビルド済み SPI からバージョンリソースを読み取る。
    static void VerifyVersion(string file)
    {
        var version = System.Diagnostics.FileVersionInfo.GetVersionInfo(file);
        var fileVersion = new Version(version.FileMajorPart, version.FileMinorPart,
                                      version.FileBuildPart, version.FilePrivatePart);
        var productVersion = new Version(version.ProductMajorPart, version.ProductMinorPart,
                                         version.ProductBuildPart, version.ProductPrivatePart);
        Check(fileVersion.ToString() == ExpectedVersion && productVersion.ToString() == ExpectedVersion &&
              version.FileVersion == ExpectedVersion && version.ProductVersion == ExpectedVersion,
              "Wrong SPI version resource");
        Check(version.OriginalFilename == (Is64Bit ? "axtxt.sph" : "axtxt.spi") &&
              version.CompanyName == "Hizuya Atsuzaki" &&
              version.Comments == "Opens text, Markdown, and HTML files as archives of BMP pages." &&
              version.FileDescription == "AXTXT Susie Plug-in" &&
              version.LegalCopyright == "Copyright (C) 2026 Hizuya Atsuzaki",
              "Wrong SPI author, comments, description, or copyright");
    }

    // SPI の INI でサイズ上限を変え、同じファイルを開き直す。
    static void VerifyFileInputLimit(string directory)
    {
        const int MiB = 1024 * 1024;
        string path = Write(directory, "file-input-limit.md", "<!--" + new string('x', MiB) + "-->\n\nLimit test\n",
                            Utf8, false);
        WriteConfiguration(path + ".document-test", "[Plugin]\nMaxFileInputMiB=1\n");
        Configuration(directory, "Consolas", "UTF-8");
        IntPtr handle;
        Check(archive(path, IntPtr.Zero, 0, out handle) == 0 && handle != IntPtr.Zero,
              "Default file input limit rejected a valid file");
        LocalFree(handle);

        Configuration(directory, "Consolas", "UTF-8", pluginOptions: "MaxFileInputMiB=1\n");
        Check(archive(path, IntPtr.Zero, 0, out handle) == 3 && handle == IntPtr.Zero,
              "Accepted a path over the configured file input limit");

        Configuration(directory, "Consolas", "UTF-8", pluginOptions: "MaxFileInputMiB=2\n");
        Check(archive(path, IntPtr.Zero, 0, out handle) == 0 && handle != IntPtr.Zero,
              "Raising the SPI limit did not restore the file");
        LocalFree(handle);
        Console.WriteLine("PASS: SPI INI file input size limit");
    }

    // 不正な Susie 呼び出しと、HLOCAL をホストに渡す前の中断を検証する。
    static void VerifyArchiveGuards(string directory)
    {
        Configuration(directory, "Consolas", "UTF-8");
        string path = Write(directory, "archive-guards.txt", "Guard test", Utf8, false);
        IntPtr handle;
        Check(archive(path, new IntPtr(1), 0, out handle) == 2 && handle == IntPtr.Zero, "Accepted a nonzero archive offset");
        Check(archive(path, IntPtr.Zero, 2, out handle) == 2 && handle == IntPtr.Zero, "Accepted an undefined archive input");
        Check(List(path) == 1, "Expected one guard test page");
        Check(extract(path, IntPtr.Zero, out handle, 0x100, IntPtr.Zero, IntPtr.Zero) == 3 && handle == IntPtr.Zero,
              "Accepted page index zero");
        Check(extract(path, new IntPtr(2), out handle, 0x100, IntPtr.Zero, IntPtr.Zero) == 3 && handle == IntPtr.Zero,
              "Accepted a page index past EOF");

        if (Is64Bit)
        {
            var highBits = new IntPtr(1L << 32);
            Check(archive(path, highBits, 0, out handle) == 2 && handle == IntPtr.Zero,
                  "GetArchiveInfo truncated the 64-bit offset");
            Check(extract(path, new IntPtr(highBits.ToInt64() + 1), out handle, 0x100, IntPtr.Zero, IntPtr.Zero) == 3 &&
                  handle == IntPtr.Zero, "GetFile truncated the 64-bit position");

            var modified = new DateTime(2110, 1, 1, 0, 0, 0, DateTimeKind.Utc);
            File.SetLastWriteTimeUtc(path, modified);
            long timestamp = (long)(modified - new DateTime(1970, 1, 1, 0, 0, 0, DateTimeKind.Utc)).TotalSeconds;
            Check(List(path, timestamp) == 1, "Incorrect archive metadata after 2106");
        }

        var callbackData = new IntPtr(Is64Bit ? (1L << 32) + 123 : 123);
        int calls = 0;
        int mask = 0;
        bool valid = true;
        Progress cancel = (current, total, data) =>
        {
            ++calls;
            valid = valid && total == 1 && data == callbackData && current >= 0 && current <= 1;
            if (current >= 0 && current <= 1) mask |= 1 << current;
            return current == 1 ? 1 : 0;
        };
        IntPtr callback = Marshal.GetFunctionPointerForDelegate(cancel);
        int status = extract(path, new IntPtr(1), out handle, 0x100, callback, callbackData);
        GC.KeepAlive(cancel);

        // 描画後に領域を解放する経路を確かめるため、最後の進捗通知で中断する。
        Check(status == 1 && handle == IntPtr.Zero && valid && calls == 2 && mask == 3,
              "Cancelling the final progress callback did not discard the BMP");
    }

    // ディスク展開のファイル名、データ、書き込み失敗と中断時の挙動を確認する。
    static void VerifyDiskOutput(IntPtr module, string directory)
    {
        var extractToDisk = (ExtractToDisk)Bind(module, "GetFile", typeof(ExtractToDisk));
        Configuration(directory, "Consolas", "UTF-8");
        string path = Write(directory, "disk-output.txt", "Disk output", Utf8, false);
        byte[] expected = SinglePage(path);
        string pageName = PageName(1);
        string output = Write(directory, pageName, "previous", Utf8, false);
        var first = new IntPtr(1);

        Progress cancel = (current, total, data) => current == total ? 1 : 0;
        int status = extractToDisk(path, first, directory, 0, Marshal.GetFunctionPointerForDelegate(cancel), IntPtr.Zero);
        GC.KeepAlive(cancel);
        Check(status == 1 && File.ReadAllText(output, Utf8) == "previous",
              "Cancelled extraction changed the existing file");

        Check(extractToDisk(path, first, directory, 0, IntPtr.Zero, IntPtr.Zero) == 0,
              "Could not extract a page to disk");
        byte[] actual = File.ReadAllBytes(output);
        Check(actual.Length == expected.Length, "Unexpected disk output size");
        SamePage(expected, actual, "disk output");

        string missing = Path.Combine(directory, "missing-output");
        Check(extractToDisk(path, first, missing, 0, IntPtr.Zero, IntPtr.Zero) == 9,
              "Expected a write error for a missing destination directory");
    }

    // Unicode 版の公開関数と、ANSI コードページ外の入出力パスを確認する。
    static void VerifyUnicodeApi(IntPtr module, string directory)
    {
        var infoW = (PluginInfoW)Bind(module, "GetPluginInfoW", typeof(PluginInfoW));
        var supportedW = (SupportedW)Bind(module, "IsSupportedW", typeof(SupportedW));
        var archiveW = (ArchiveInfoW)Bind(module, "GetArchiveInfoW", typeof(ArchiveInfoW));
        var fileInfoW = (FileInfoW)Bind(module, "GetFileInfoW", typeof(FileInfoW));
        var extractW = (ExtractW)Bind(module, "GetFileW", typeof(ExtractW));
        var extractToDiskW = (ExtractToDiskW)Bind(module, "GetFileW", typeof(ExtractToDiskW));

        var buffer = new StringBuilder(80);
        Check(infoW(0, buffer, buffer.Capacity) == 4 && buffer.ToString() == "00AM", "GetPluginInfoW index 0");
        Check(infoW(2, buffer, buffer.Capacity) == 5 && buffer.ToString() == "*.TXT", "GetPluginInfoW index 2");
        Check(infoW(8, buffer, buffer.Capacity) == 6 && buffer.ToString() == "*.html", "GetPluginInfoW index 8");
        Check(infoW(10, buffer, buffer.Capacity) == 5 && buffer.ToString() == "*.htm", "GetPluginInfoW index 10");
        Check(infoW(14, buffer, buffer.Capacity) == 0, "GetPluginInfoW index 14");

        Configuration(directory, "Consolas", "UTF-8");
        const string nonAscii = "\U0001F642";
        const string body = "Unicode path";
        string path = Write(directory, "unicode-" + nonAscii + ".txt", body, Utf8, false);
        string reference = Write(directory, "unicode-reference.txt", body, Utf8, false);
        byte[] expected = SinglePage(reference);
        var ansi = Encoding.GetEncoding((int)GetACP());
        bool outsideAnsi = ansi.GetString(ansi.GetBytes(nonAscii)) != nonAscii;
        Check(outsideAnsi || ansi.CodePage == 65001, "Unicode fixture fits in the active ANSI code page");
        Check(supportedW(path, IntPtr.Zero) == 1, "IsSupportedW rejected the Unicode path");

        const int widenedNameBytes = 200;
        int entrySize = EntrySize + 2 * widenedNameBytes;
        int filenameOffset = FileNameOffset + widenedNameBytes;
        IntPtr handle;
        Check(archiveW(path, IntPtr.Zero, 0, out handle) == 0 && handle != IntPtr.Zero, "GetArchiveInfoW failed");
        try
        {
            Check(LocalSize(handle).ToUInt64() >= (ulong)(2 * entrySize), "Short fileInfoW array");
            IntPtr entry = LocalLock(handle);
            Check(entry != IntPtr.Zero, "Could not lock fileInfoW array");
            try
            {
                Check(ReadArchiveNumber(entry, PositionOffset) == 1 &&
                      ReadArchiveNumber(entry, FileSizeOffset) == BitmapSize &&
                      Marshal.PtrToStringUni(IntPtr.Add(entry, filenameOffset)) == PageName(1) &&
                      Marshal.ReadByte(entry, entrySize) == 0, "Invalid fileInfoW entry or terminator");
            }
            finally { LocalUnlock(handle); }
        }
        finally { LocalFree(handle); }

        var first = new IntPtr(1);
        IntPtr details = Marshal.AllocHGlobal(entrySize);
        try
        {
            Check(fileInfoW(path, first, PageName(1).ToUpperInvariant(), 0x80, details) == 0 &&
                  ReadArchiveNumber(details, PositionOffset) == 1 &&
                  Marshal.PtrToStringUni(IntPtr.Add(details, filenameOffset)) == PageName(1),
                  "GetFileInfoW failed on the listed position");
        }
        finally { Marshal.FreeHGlobal(details); }

        Check(extractW(path, first, out handle, 0x100, IntPtr.Zero, IntPtr.Zero) == 0 &&
              handle != IntPtr.Zero, "GetFileW memory output failed");
        byte[] memory = new byte[expected.Length];
        try
        {
            Check(LocalSize(handle).ToUInt64() >= (ulong)memory.Length, "Short GetFileW bitmap");
            IntPtr bitmap = LocalLock(handle);
            Check(bitmap != IntPtr.Zero, "Could not lock GetFileW bitmap");
            try { Marshal.Copy(bitmap, memory, 0, memory.Length); }
            finally { LocalUnlock(handle); }
        }
        finally { LocalFree(handle); }
        SamePage(expected, memory, "GetFileW memory output");

        string outputDirectory = Path.Combine(directory, "output-" + nonAscii);
        Directory.CreateDirectory(outputDirectory);
        string output = Path.Combine(outputDirectory, PageName(1));
        try
        {
            Check(extractToDiskW(path, first, outputDirectory, 0, IntPtr.Zero, IntPtr.Zero) == 0,
                  "GetFileW disk output failed");
            byte[] disk = File.ReadAllBytes(output);
            Check(disk.Length == expected.Length, "Unexpected GetFileW disk output size");
            SamePage(expected, disk, "GetFileW disk output");
        }
        finally
        {
            File.Delete(output);
            Directory.Delete(outputDirectory);
        }

        Console.WriteLine("PASS: Unicode archive API, input and output paths (ACP " + ansi.CodePage +
                          ", fixture outside ACP: " + outsideAnsi + ")");
    }

    // HLOCAL が指す BMP を、呼び出し側による解放前に検証してコピーする。
    static byte[] MemoryBitmap(IntPtr handle, string label)
    {
        Check(LocalSize(handle).ToUInt64() >= (ulong)BitmapSize, label + ": short bitmap");
        IntPtr data = LocalLock(handle);
        Check(data != IntPtr.Zero, label + ": could not lock bitmap");
        var bitmap = new byte[BitmapSize];
        try { Marshal.Copy(data, bitmap, 0, bitmap.Length); }
        finally { LocalUnlock(handle); }
        Check(bitmap[0] == 'B' && bitmap[1] == 'M' &&
              BitConverter.ToInt32(bitmap, 2) == BitmapSize, label + ": invalid BMP");
        return bitmap;
    }

    // 指定の出力モードで、拒否または有効な BMP のメモリー展開を確認する。
    static byte[] DestinationPage(Extract read, string path, uint mode, bool rejected, string label)
    {
        IntPtr handle;
        int result = read(path, new IntPtr(1), out handle, mode, IntPtr.Zero, IntPtr.Zero);
        try
        {
            if (rejected)
            {
                Check(result == 2 && handle == IntPtr.Zero, label + ": expected Unsupported, got " + result);
                return null;
            }
            Check(result == 0 && handle != IntPtr.Zero, label + ": expected a memory handle, got " + result);
            return MemoryBitmap(handle, label);
        }
        finally { if (handle != IntPtr.Zero) LocalFree(handle); }
    }

    // プラグインごとに独立した INI を用意し、ANSI と Unicode の両方を確認する。
    static void VerifyStrictDestination(string build, string directory)
    {
        string path = Write(directory, "destination-mode.txt", "Archive destination mode", Utf8, false);
        foreach (string setting in new[] { "Default", "Off", "On" })
        {
            string copy = Path.Combine(directory, "destination-" + setting + Path.GetExtension(build));
            File.Copy(build, copy);
            string value = setting == "Default" ? "" : "StrictGetFileDestination=" + setting + "\n";
            WriteConfiguration(Path.ChangeExtension(copy, ".ini"),
                               "[Plugin]\n" + value + "\n[Document]\nWidth=" + Width + "\nHeight=" + Height + "\n" +
                               "MarginLeft=8\nMarginTop=8\nMarginRight=8\nMarginBottom=8\n");
            IntPtr module = LoadLibrary(copy);
            if (module == IntPtr.Zero)
                throw new System.ComponentModel.Win32Exception(Marshal.GetLastWin32Error(), "Could not load " + copy);
            try
            {
                var ansi = (Extract)Bind(module, "GetFile", typeof(Extract));
                var wide = (ExtractW)Bind(module, "GetFileW", typeof(ExtractW));
                Extract[] readers = { ansi, wide.Invoke };
                string[] names = { "GetFile", "GetFileW" };
                for (int i = 0; i < readers.Length; ++i)
                {
                    string label = names[i] + " (" + setting + ")";
                    bool strict = setting == "On";
                    byte[] compatible = DestinationPage(readers[i], path, 0x700, strict, label + " 0x700");
                    byte[] standard = DestinationPage(readers[i], path, 0x100, false, label + " 0x100");
                    if (!strict) SamePage(standard, compatible, label + " 0x700");
                    DestinationPage(readers[i], path, 0x701, true, label + " 0x701");
                }
            }
            finally { FreeLibrary(module); }
        }
        Console.WriteLine("PASS: GetFile/GetFileW 0x700 with default, Off, and On");
    }

    // メモリー書庫の一覧を読み、ホストが後続の要求に使う position を取得する。
    static int[] MemoryPositions(ArchiveInfoPointer list, IntPtr input, int length, int pages, bool unicode)
    {
        IntPtr handle;
        Check(list(input, new IntPtr(length), 1, out handle) == 0 && handle != IntPtr.Zero,
              "GetArchiveInfo memory input failed");
        try
        {
            int entrySize = unicode ? (Is64Bit ? 848 : 828) : EntrySize;
            int nameOffset = unicode ? (Is64Bit ? 440 : 424) : FileNameOffset;
            Check(LocalSize(handle).ToUInt64() >= (ulong)((pages + 1) * entrySize), "Short memory archive list");
            IntPtr entries = LocalLock(handle);
            Check(entries != IntPtr.Zero, "Could not lock memory archive list");
            try
            {
                var positions = new int[pages];
                for (int i = 0; i < pages; ++i)
                {
                    IntPtr entry = IntPtr.Add(entries, i * entrySize);
                    IntPtr name = IntPtr.Add(entry, nameOffset);
                    positions[i] = checked((int)ReadArchiveNumber(entry, PositionOffset));
                    Check(Marshal.PtrToStringAnsi(entry) == "stored" &&
                          (unicode ? Marshal.PtrToStringUni(name) : Marshal.PtrToStringAnsi(name)) == PageName(i + 1) &&
                          positions[i] == i &&
                          ReadArchiveNumber(entry, CompressedSizeOffset) == length - positions[i] &&
                          ReadArchiveNumber(entry, FileSizeOffset) == BitmapSize &&
                          ReadArchiveNumber(entry, TimestampOffset) == 0, "Invalid memory archive metadata");
                }
                Check(Marshal.ReadByte(entries, pages * entrySize) == 0, "Missing memory archive terminator");
                return positions;
            }
            finally { LocalUnlock(handle); }
        }
        finally { LocalFree(handle); }
    }

    // メモリー入力で列挙したオフセットを使い、同じ本文をディスクから展開した BMP と比較する。
    static void VerifyMemoryInput(IntPtr module, string directory, bool unicode)
    {
        string suffix = unicode ? "W" : "";
        var list = (ArchiveInfoPointer)Bind(module, "GetArchiveInfo" + suffix, typeof(ArchiveInfoPointer));
        var read = (ExtractPointer)Bind(module, "GetFile" + suffix, typeof(ExtractPointer));
        FileInfoPointer find;
        ExtractPointerToDisk save;
        if (unicode)
        {
            find = ((FileInfoPointerW)Bind(module, "GetFileInfoW", typeof(FileInfoPointerW))).Invoke;
            save = ((ExtractPointerToDiskW)Bind(module, "GetFileW", typeof(ExtractPointerToDiskW))).Invoke;
        }
        else
        {
            find = (FileInfoPointer)Bind(module, "GetFileInfo", typeof(FileInfoPointer));
            save = (ExtractPointerToDisk)Bind(module, "GetFile", typeof(ExtractPointerToDisk));
        }

        Configuration(directory, "Consolas", "UTF-8");
        var body = new StringBuilder();
        for (int i = 1; i <= 16; ++i) body.AppendFormat("Line {0:D2} \u65e5\u672c\u8a9e\r\n", i);
        Encoding textEncoding = unicode ? Encoding.Unicode : new UTF8Encoding(true);
        string reference = Write(directory, "memory-reference" + suffix + ".txt", body.ToString(), textEncoding, true);
        byte[] bytes = File.ReadAllBytes(reference);
        int pages = List(reference);
        Check(pages > 1, "Expected the memory fixture to have multiple pages");

        IntPtr source = Marshal.AllocHGlobal(bytes.Length + 1);
        IntPtr copy = Marshal.AllocHGlobal(bytes.Length);
        IntPtr other = Marshal.AllocHGlobal(1);
        IntPtr details = Marshal.AllocHGlobal(unicode ? (Is64Bit ? 848 : 828) : EntrySize);
        try
        {
            Marshal.Copy(bytes, 0, source, bytes.Length);
            Marshal.WriteByte(source, bytes.Length, 0xff);
            Marshal.Copy(bytes, 0, copy, bytes.Length);
            Marshal.WriteByte(other, (byte)'X');
            IntPtr handle;
            var length = new IntPtr(bytes.Length);
            Check(list(IntPtr.Zero, length, 1, out handle) == 3 && handle == IntPtr.Zero, "Accepted a null input pointer");
            Check(list(source, new IntPtr(-1), 1, out handle) == 3 && handle == IntPtr.Zero, "Accepted a negative byte count");
            if (Is64Bit)
                Check(list(source, new IntPtr((1L << 32) + bytes.Length), 1, out handle) == 3 && handle == IntPtr.Zero,
                      "Truncated the 64-bit input length");

            Check(find(source, length, PageName(2).ToUpperInvariant(), 0x81, details) == 0 &&
                  ReadArchiveNumber(details, PositionOffset) == 1, "GetFileInfo could not open a full memory image");
            int[] positions = MemoryPositions(list, source, bytes.Length, pages, unicode);
            MemoryPositions(list, other, 0, 1, unicode);
            Check(find(IntPtr.Add(source, positions[1]), new IntPtr(bytes.Length - positions[1]), PageName(2), 1, details) == 0 &&
                  ReadArchiveNumber(details, PositionOffset) == positions[1], "GetFileInfo could not match a shifted pointer");

            for (int i = 0; i < pages; ++i)
            {
                int position = positions[i];
                IntPtr input = IntPtr.Add(i == pages - 1 ? copy : source, position);
                Check(read(input, new IntPtr(bytes.Length - position), out handle, 0x101, IntPtr.Zero, IntPtr.Zero) == 0 &&
                      handle != IntPtr.Zero, "GetFile could not extract memory page " + (i + 1));
                try { SamePage(Page(reference, i + 1), MemoryBitmap(handle, "Memory input"), "Memory input"); }
                finally { LocalFree(handle); }
            }

            string output = Path.Combine(directory, "memory-disk" + suffix);
            Directory.CreateDirectory(output);
            string bitmapPath = Path.Combine(output, PageName(2));
            try
            {
                Check(save(IntPtr.Add(source, positions[1]), new IntPtr(bytes.Length - positions[1]), output, 1,
                           IntPtr.Zero, IntPtr.Zero) == 0, "Memory input to disk output failed");
                byte[] disk = File.ReadAllBytes(bitmapPath);
                Check(disk.Length == BitmapSize, "Unexpected disk output size");
                SamePage(Page(reference, 2), disk, "Memory input to disk output");
            }
            finally
            {
                File.Delete(bitmapPath);
                Directory.Delete(output);
            }
        }
        finally
        {
            Marshal.FreeHGlobal(details);
            Marshal.FreeHGlobal(other);
            Marshal.FreeHGlobal(copy);
            Marshal.FreeHGlobal(source);
        }
        Console.WriteLine("PASS: memory TXT list, lookup and extraction via " + (unicode ? "Unicode" : "ANSI") + " API");
    }

    // 件数とバイト数のどちらでも、古いメモリー書庫から保持範囲を外れることを確認する。
    static void VerifyMemoryArchiveLimits(IntPtr module, string directory)
    {
        var list = (ArchiveInfoPointer)Bind(module, "GetArchiveInfo", typeof(ArchiveInfoPointer));
        var read = (ExtractPointer)Bind(module, "GetFile", typeof(ExtractPointer));
        const int Size = 600 * 1024;
        byte[] a = Utf8.GetBytes(new string('a', Size));
        byte[] b = Utf8.GetBytes(new string('b', Size));
        var length = new IntPtr(Size);
        IntPtr first = Marshal.AllocHGlobal(Size);
        IntPtr second = Marshal.AllocHGlobal(Size);
        try
        {
            Marshal.Copy(a, 0, first, Size);
            Marshal.Copy(b, 0, second, Size);
            string[] limits = {
                "MaxMemoryArchiveCount=1\nMaxMemoryArchiveTotalMiB=2\n",
                "MaxMemoryArchiveCount=2\nMaxMemoryArchiveTotalMiB=1\n",
                "MaxMemoryArchiveCount=2\nMaxMemoryArchiveTotalMiB=2\n"
            };
            for (int i = 0; i < limits.Length; ++i)
            {
                Configuration(directory, "Consolas", "UTF-8", pluginOptions: limits[i]);
                foreach (IntPtr source in new[] { first, second })
                {
                    IntPtr items;
                    Check(list(source, length, 1, out items) == 0 && items != IntPtr.Zero,
                          "Could not list a memory archive within the per-input limit");
                    LocalFree(items);
                }

                IntPtr page;
                int status = read(first, length, out page, 0x101, IntPtr.Zero, IntPtr.Zero);
                bool bothRetained = i == limits.Length - 1;
                try
                {
                    Check(bothRetained ? status == 0 && page != IntPtr.Zero : status == 3 && page == IntPtr.Zero,
                          "Unexpected older memory archive status for " + limits[i]);
                }
                finally { if (page != IntPtr.Zero) LocalFree(page); }

                status = read(second, length, out page, 0x101, IntPtr.Zero, IntPtr.Zero);
                try { Check(status == 0 && page != IntPtr.Zero, "Newest memory archive was evicted"); }
                finally { if (page != IntPtr.Zero) LocalFree(page); }
            }
        }
        finally
        {
            Marshal.FreeHGlobal(second);
            Marshal.FreeHGlobal(first);
        }
        Console.WriteLine("PASS: SPI INI memory archive count and total size limits");
    }

    // ビルドしたプラグインの公開関数を結び付け、一時フォルダーで自動テストを実行する。
    public static void Run(string build, string directory)
    {
        VerifyVersion(build);
        string renamed = Path.Combine(directory, "renamed" + Path.GetExtension(build));
        File.Copy(build, renamed);
        Configuration(directory, "AXTXT Font That Does Not Exist, Yu Gothic, Meiryo", "EUC-JP,CP932");
        IntPtr module = LoadLibrary(renamed);
        if (module == IntPtr.Zero)
            throw new System.ComponentModel.Win32Exception(Marshal.GetLastWin32Error(), "Could not load " + renamed);
        try
        {
            info = (PluginInfo)Bind(module, "GetPluginInfo", typeof(PluginInfo));
            supported = (Supported)Bind(module, "IsSupported", typeof(Supported));
            archive = (ArchiveInfo)Bind(module, "GetArchiveInfo", typeof(ArchiveInfo));
            fileInfo = (FileInfo)Bind(module, "GetFileInfo", typeof(FileInfo));
            extract = (Extract)Bind(module, "GetFile", typeof(Extract));
            var configure = (Configure)Bind(module, "ConfigurationDlg", typeof(Configure));
            Check(configure(IntPtr.Zero, -1) == -1, "Unexpected ConfigurationDlg result");

            PluginText(0, "00AM");
            PluginText(1, "AXTXT Susie Plug-in Version " + ExpectedVersion + " Copyright (C) 2026 Hizuya Atsuzaki");
            PluginText(2, "*.TXT");
            PluginText(3, "Text document");
            PluginText(4, "*.log");
            PluginText(6, "*.md");
            PluginText(8, "*.html");
            PluginText(10, "*.htm");
            PluginText(12, "*.xmarkup");
            PluginText(14, "");
            Check(supported("novel.txt", IntPtr.Zero) == 1 && supported("sample.LOG", IntPtr.Zero) == 1 &&
                  supported("article.MD", IntPtr.Zero) == 1 && supported("archive.zip", IntPtr.Zero) == 0, "Extensions in the renamed INI were not applied");
            VerifyEncodings(directory);
            VerifyMarkdown(directory);
            VerifyHtml(directory);
            VerifyConfiguredHtmlStylesheets(directory);
            VerifyLayout(directory);
            VerifyRendering(directory);
            VerifyFontWeight(directory);
            VerifyConfigurationLayers(directory);
            VerifyPageNumbers(directory);
            VerifyArchiveGuards(directory);
            VerifyFileInputLimit(directory);
            VerifyDiskOutput(module, directory);
            VerifyUnicodeApi(module, directory);
            VerifyMemoryInput(module, directory, false);
            VerifyMemoryInput(module, directory, true);
            VerifyMemoryArchiveLimits(module, directory);
        }
        finally { FreeLibrary(module); }

        VerifyStrictDestination(build, directory);

        Console.WriteLine("PASS (" + (Is64Bit ? "x64" : "x86") + "): version resource, archive guards, disk output, renamed and layered INIs, extensions, Markdown, HTML, auto encodings, rules, priority, pagination, page numbers, timestamps, rendering options, font weight, system font fallback, and color emoji");
    }
}
'@
# 埋め込んだソースから、一時的なテストホストをコンパイルする。
Add-Type -ReferencedAssemblies System.Drawing -TypeDefinition $code
$fixture = Join-Path $env:TEMP ('AXTXT-smoke-' + [Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $fixture | Out-Null
try {
    [AxtxtSmoke]::Run($plugin, $fixture)
} finally {
    $target = Get-Item -LiteralPath $fixture
    $temp = (Resolve-Path -LiteralPath $env:TEMP).ProviderPath
    if ($target.Parent.FullName -ne $temp -or $target.Name -notmatch '^AXTXT-smoke-[0-9a-f]{32}$' -or
        ($target.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
        throw "Unexpected smoke test fixture path: $fixture"
    }
    Remove-Item -LiteralPath $target.FullName -Recurse -Force
}
