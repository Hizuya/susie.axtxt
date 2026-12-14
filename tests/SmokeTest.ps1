# x86 プロセスから Susie プラグインの API を呼び出して自動テストを実行する。
$ErrorActionPreference = 'Stop'
if ([IntPtr]::Size -ne 4) {
    $ps32 = Join-Path $env:WINDIR 'SysWOW64\WindowsPowerShell\v1.0\powershell.exe'
    & $ps32 -NoProfile -File $PSCommandPath
    exit $LASTEXITCODE
}

$plugin = Join-Path (Split-Path -Parent $PSScriptRoot) 'bin\axtxt.spi'
if (!(Test-Path -LiteralPath $plugin -PathType Leaf)) {
    throw 'Build bin\axtxt.spi with the VS2013 x86 makefile first.'
}

$code = @'
using System;
using System.Drawing;
using System.IO;
using System.Runtime.InteropServices;
using System.Text;

// x86 の Susie ホストと同じ ABI で AXTXT を呼び出すスモークテスト。
public static class AxtxtSmoke
{
    // リソースと GetPluginInfo が返すバージョンの期待値。
    const string ExpectedVersion = "1.4.0.0";

    // SPI を改名して読み込み、SPI と同名の INI を参照することも確認する。
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode)]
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
    delegate int Supported(string path, uint input);
    // 仮想書庫の項目一覧を取得するためのシグネチャ。
    [UnmanagedFunctionPointer(CallingConvention.StdCall, CharSet = CharSet.Ansi)]
    delegate int ArchiveInfo(string path, int offset, uint flags, out IntPtr handle);
    // ファイル名で仮想書庫の項目を探すためのシグネチャ。
    [UnmanagedFunctionPointer(CallingConvention.StdCall, CharSet = CharSet.Ansi)]
    delegate int FileInfo(string path, int offset, string name, uint flags, IntPtr info);
    // ディスク入力とメモリ出力で1ページを取得するためのシグネチャ。
    [UnmanagedFunctionPointer(CallingConvention.StdCall, CharSet = CharSet.Ansi)]
    delegate int Extract(string path, int position, out IntPtr handle, uint flags, IntPtr callback, int data);

    // x86 Susie の fileInfo 項目のサイズ。
    const int EntrySize = 428;
    // Susie の fileInfo 項目にある ANSI ファイル名のバイトオフセット。
    const int FileNameOffset = 224;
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
    static int List(string path, int? timestamp = null)
    {
        IntPtr handle;
        int status = archive(path, 0, 0, out handle);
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
                    Check(Marshal.ReadInt32(entry, 8) == index + 1 &&
                          Marshal.ReadInt32(entry, 16) == BitmapSize &&
                          Marshal.PtrToStringAnsi(IntPtr.Add(entry, FileNameOffset)) == PageName(index + 1),
                          "Invalid page metadata");
                    if (timestamp.HasValue)
                        Check(Marshal.ReadInt32(entry, 20) == timestamp.Value, "Incorrect page timestamp");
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
        int status = extract(path, number, out handle, 0x100, IntPtr.Zero, 0);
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

    // テストで共通して使うページ寸法を指定した SPI の INI を書き込む。
    static void Configuration(string directory, string fonts, string priority, string rendering = "")
    {
        Write(directory, "renamed.ini",
             "[Plugin]\nExtensions=.TXT, *.log, md\nFolderIniExtension=.rules-test\nFileIniExtension=.document-test\n" +
             "[Document]\nEncodingPriority=" + priority +
             "\nFontFamily=" + fonts + "\nFontSize=18\nLineSpacing=6\nTextColor=#202020\nBackgroundColor=#F0E8D9\n" +
             rendering + "Width=192\nHeight=128\nMarginLeft=8\nMarginTop=8\nMarginRight=8\nMarginBottom=8\n", Utf8, false);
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

        string rules = Write(directory, ".rules-test", "[Document:*.log]\nEncoding=CP932\n[Document:report?.log]\nEncoding=EUC-JP\n[Document:report1.LOG]\nEncoding=UTF-16LE\n", Utf8, true);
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
        int timestamp = (int)(modified - new DateTime(1970, 1, 1, 0, 0, 0, DateTimeKind.Utc)).TotalSeconds;
        int count = List(multipage, timestamp);
        Check(count > 2, "Wrapping a long text did not make multiple pages");
        IntPtr details = Marshal.AllocHGlobal(EntrySize);
        try
        {
            Check(fileInfo(multipage, 0, PageName(count), 0, details) == 0 &&
                  Marshal.ReadInt32(details, 8) == count &&
                  Marshal.ReadInt32(details, 20) == timestamp, "Incorrect final-page metadata from GetFileInfo");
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
        File.WriteAllText(ini, File.ReadAllText(ini, Utf8).Replace("TextColor=#202020\n", ""), Utf8);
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
            "[Plugin]\nFileIniExtension=.wrong\nExtensions=zip\n" +
            "[Document]\nEncoding=CP932\nFontWeight=700\nGrayscaleContrast=3\nLineSpacing=9\n" +
            "[Document:chapter*.log]\nFontSize=invalid\n" +
            "[Document:chapter?.log]\nFontSize=18\n" +
            "[Document:chapter1.log]\nRenderingMode=Natural\n", Utf8, true);
        File.SetAttributes(rules, FileAttributes.Hidden);
        string sidecar = Write(folder, "chapter1.log.document-test",
            "[Document]\nEncoding=Auto\nLineSpacing=6\n" +
            "[Document:chapter1.log]\nFontWeight=1\n", Utf8, true);
        File.SetAttributes(sidecar, FileAttributes.Hidden);

        Configuration(directory, font, priority,
            "Encoding=CP932\nFontSize=16\nFontWeight=400\nGamma=2.4\n" +
            "[Document:chapter*.log]\nGamma=1.8\nFontWeight=400\n" +
            "[Document:chapter1.log]\nFontWeight=500\n");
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

        Configuration(directory, font, priority, footer + "PageNumberMargin=42\n");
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
        Configuration(directory, font, priority, footer + "PageNumberFormat=N\nPageNumberFontSize=Auto\n");
        Check(InkBounds(SinglePage(empty)).Height > small, "The page number font size was not applied");

        Configuration(directory, font, priority, footer + "PageNumberMargin=999\n");
        IntPtr handle;
        Check(archive(document, 0, 0, out handle) == 3 && handle == IntPtr.Zero,
              "The page should be rejected if one body line cannot fit");
    }

    // Win32 は SPI の公開関数と同じ stdcall でこのコールバックを呼び出す。
    [UnmanagedFunctionPointer(CallingConvention.StdCall)]
    delegate int Progress(int current, int total, int data);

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
        Check(version.CompanyName == "Hizuya Atsuzaki" &&
              version.Comments == "Opens text and Markdown files as archives of BMP pages." &&
              version.FileDescription == "AXTXT Susie Plug-in" &&
              version.LegalCopyright == "Copyright (C) 2026 Hizuya Atsuzaki",
              "Wrong SPI author, comments, description, or copyright");
    }

    // 不正な Susie 呼び出しと、HLOCAL をホストに渡す前の中断を検証する。
    static void VerifyArchiveGuards(string directory)
    {
        Configuration(directory, "Consolas", "UTF-8");
        string path = Write(directory, "archive-guards.txt", "Guard test", Utf8, false);
        IntPtr handle;
        Check(archive(path, 1, 0, out handle) == 2 && handle == IntPtr.Zero, "Accepted a nonzero archive offset");
        Check(archive(path, 0, 1, out handle) == 2 && handle == IntPtr.Zero, "Accepted a memory archive input");
        Check(List(path) == 1, "Expected one guard test page");
        Check(extract(path, 0, out handle, 0x100, IntPtr.Zero, 0) == 3 && handle == IntPtr.Zero,
              "Accepted page index zero");
        Check(extract(path, 2, out handle, 0x100, IntPtr.Zero, 0) == 3 && handle == IntPtr.Zero,
              "Accepted a page index past EOF");

        int calls = 0;
        int mask = 0;
        bool valid = true;
        Progress cancel = (current, total, data) =>
        {
            ++calls;
            valid = valid && total == 1 && data == 123 && current >= 0 && current <= 1;
            if (current >= 0 && current <= 1) mask |= 1 << current;
            return current == 1 ? 1 : 0;
        };
        IntPtr callback = Marshal.GetFunctionPointerForDelegate(cancel);
        int status = extract(path, 1, out handle, 0x100, callback, 123);
        GC.KeepAlive(cancel);

        // 描画後に領域を解放する経路を確かめるため、最後の進捗通知で中断する。
        Check(status == 1 && handle == IntPtr.Zero && valid && calls == 2 && mask == 3,
              "Cancelling the final progress callback did not discard the BMP");
    }

    // ビルドした SPI の公開関数を結び付け、一時フォルダーで自動テストを実行する。
    public static void Run(string build, string directory)
    {
        VerifyVersion(build);
        string renamed = Path.Combine(directory, "renamed.spi");
        File.Copy(build, renamed);
        Configuration(directory, "AXTXT Font That Does Not Exist, Yu Gothic, Meiryo", "EUC-JP,CP932");
        IntPtr module = LoadLibrary(renamed);
        Check(module != IntPtr.Zero, "Could not load renamed x86 SPI");
        try
        {
            info = (PluginInfo)Bind(module, "GetPluginInfo", typeof(PluginInfo));
            supported = (Supported)Bind(module, "IsSupported", typeof(Supported));
            archive = (ArchiveInfo)Bind(module, "GetArchiveInfo", typeof(ArchiveInfo));
            fileInfo = (FileInfo)Bind(module, "GetFileInfo", typeof(FileInfo));
            extract = (Extract)Bind(module, "GetFile", typeof(Extract));

            PluginText(0, "00AM");
            PluginText(1, "AXTXT Susie Plug-in Version " + ExpectedVersion + " Copyright (C) 2026 Hizuya Atsuzaki");
            PluginText(2, "*.TXT");
            PluginText(3, "Text document");
            PluginText(4, "*.log");
            PluginText(6, "*.md");
            PluginText(8, "");
            Check(supported("novel.txt", 0) == 1 && supported("sample.LOG", 0) == 1 &&
                  supported("article.MD", 0) == 1 && supported("archive.zip", 0) == 0, "Extensions in the renamed INI were not applied");
            VerifyEncodings(directory);
            VerifyMarkdown(directory);
            VerifyLayout(directory);
            VerifyRendering(directory);
            VerifyFontWeight(directory);
            VerifyConfigurationLayers(directory);
            VerifyPageNumbers(directory);
            VerifyArchiveGuards(directory);
        }
        finally { FreeLibrary(module); }

        Console.WriteLine("PASS: version resource, archive guards, renamed and layered INIs, extensions, Markdown, auto encodings, rules, priority, pagination, page numbers, timestamps, rendering options, font weight, system font fallback, and color emoji");
    }
}
'@
# 埋め込んだソースから、一時的な x86 テストホストをコンパイルする。
Add-Type -ReferencedAssemblies System.Drawing -TypeDefinition $code
$fixture = Join-Path $PSScriptRoot ('run-' + [Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $fixture | Out-Null
try {
    [AxtxtSmoke]::Run($plugin, $fixture)
} finally {
    $nested = Join-Path $fixture 'nested'
    if (Test-Path -LiteralPath $nested) {
        Get-ChildItem -LiteralPath $nested -File -Force | ForEach-Object {
            Remove-Item -LiteralPath $_.FullName -Force
        }
        Remove-Item -LiteralPath $nested
    }
    Get-ChildItem -LiteralPath $fixture -File -Force | ForEach-Object {
        Remove-Item -LiteralPath $_.FullName -Force
    }
    Remove-Item -LiteralPath $fixture
}
