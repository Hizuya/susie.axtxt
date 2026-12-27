!IFNDEF ARCH
ARCH = x86
!ENDIF

!IF "$(ARCH)" == "x86"
PLUGIN_EXT = spi
DEF = axtxt.def
!ELSEIF "$(ARCH)" == "x64"
PLUGIN_EXT = sph
DEF = axtxt-x64.def
RCFLAGS = /d AXTXT_X64
!ELSE
!ERROR ARCH must be x86 or x64.
!ENDIF

BINDIR = ..\bin\$(ARCH)
OBJDIR = ..\obj\$(ARCH)
DISTDIR = ..\dist
PLUGIN = $(BINDIR)\axtxt.$(PLUGIN_EXT)
CONFIG = $(BINDIR)\axtxt.ini
MD4C_DIR = vendor\md4c
MD4C_SRC = $(MD4C_DIR)\src
MD4C_LICENSE_SOURCE = $(MD4C_DIR)\LICENSE.md
LITEHTML = vendor\litehtml
GUMBO = $(LITEHTML)\src\gumbo
LITEHTML_LIB = $(OBJDIR)\litehtml\litehtml.lib
GUMBO_LIB = $(OBJDIR)\gumbo\gumbo.lib
OBJECTS = $(OBJDIR)\html.obj $(OBJDIR)\axtxt.obj $(OBJDIR)\settings.obj $(OBJDIR)\encoding.obj $(OBJDIR)\layout.obj $(OBJDIR)\configuration.obj $(OBJDIR)\preview.obj $(OBJDIR)\markdown.obj $(OBJDIR)\md4c.obj $(OBJDIR)\entity.obj
RESOURCE = $(OBJDIR)\axtxt.res
IMPLIB = $(OBJDIR)\axtxt.lib
EXPORTS = $(OBJDIR)\axtxt.exp
CXXFLAGS = /nologo /c /W4 /WX /O2 /MT /EHsc /std:c++17

all: $(PLUGIN) $(CONFIG)

$(OBJDIR)\axtxt.obj: axtxt.cpp common.h html.h configuration.h resource.h Makefile
	@if not exist "$(OBJDIR)\." mkdir "$(OBJDIR)"
	cl $(CXXFLAGS) /Fo"$@" axtxt.cpp

$(OBJDIR)\settings.obj: settings.cpp common.h Makefile
	@if not exist "$(OBJDIR)\." mkdir "$(OBJDIR)"
	cl $(CXXFLAGS) /Fo"$@" settings.cpp

$(OBJDIR)\encoding.obj: encoding.cpp common.h Makefile
	@if not exist "$(OBJDIR)\." mkdir "$(OBJDIR)"
	cl $(CXXFLAGS) /Fo"$@" encoding.cpp

$(OBJDIR)\layout.obj: layout.cpp layout.h html.h common.h Makefile
	@if not exist "$(OBJDIR)\." mkdir "$(OBJDIR)"
	cl $(CXXFLAGS) /Fo"$@" layout.cpp

$(OBJDIR)\configuration.obj: configuration.cpp configuration.h common.h resource.h Makefile
	@if not exist "$(OBJDIR)\." mkdir "$(OBJDIR)"
	cl $(CXXFLAGS) /Fo"$@" configuration.cpp

$(OBJDIR)\preview.obj: preview.cpp configuration.h layout.h common.h resource.h Makefile
	@if not exist "$(OBJDIR)\." mkdir "$(OBJDIR)"
	cl $(CXXFLAGS) /Fo"$@" preview.cpp

$(OBJDIR)\markdown.obj: markdown.cpp common.h $(MD4C_SRC)\md4c.h $(MD4C_SRC)\entity.h Makefile
	cl $(CXXFLAGS) /DMD4C_USE_UTF16 /Fo"$@" markdown.cpp

$(OBJDIR)\md4c.obj: $(MD4C_SRC)\md4c.c $(MD4C_SRC)\md4c.h Makefile
	cl /nologo /c /TC /std:c11 /W3 /WX /O2 /MT /DMD4C_USE_UTF16 /Fo"$@" $(MD4C_SRC)\md4c.c

$(OBJDIR)\entity.obj: $(MD4C_SRC)\entity.c $(MD4C_SRC)\entity.h Makefile
	cl /nologo /c /TC /std:c11 /W3 /WX /O2 /MT /Fo"$@" $(MD4C_SRC)\entity.c

$(RESOURCE): axtxt.rc resource.h preview-rashomon.txt Makefile
	@if not exist "$(OBJDIR)\." mkdir "$(OBJDIR)"
	rc /nologo $(RCFLAGS) /fo"$@" axtxt.rc

$(OBJDIR)\html.obj: html.cpp html.h common.h vendor\litehtml\include\litehtml.h vendor\litehtml\include\litehtml\*.h Makefile
	@if not exist "$(OBJDIR)\." mkdir "$(OBJDIR)"
	cl $(CXXFLAGS) /external:Ivendor\litehtml\include /external:W0 /Fo"$@" html.cpp

$(PLUGIN): $(OBJECTS) $(LITEHTML_LIB) $(GUMBO_LIB) $(RESOURCE) $(DEF) Makefile
	@if not exist "$(BINDIR)\." mkdir "$(BINDIR)"
	link /nologo /dll /machine:$(ARCH) /manifest:embed /def:$(DEF) /out:"$@" /implib:"$(IMPLIB)" $(OBJECTS) $(LITEHTML_LIB) $(GUMBO_LIB) "$(RESOURCE)" kernel32.lib user32.lib gdi32.lib comctl32.lib comdlg32.lib uxtheme.lib shell32.lib version.lib dwrite.lib d2d1.lib ole32.lib windowscodecs.lib

$(CONFIG): axtxt.ini
	@if not exist "$(BINDIR)\." mkdir "$(BINDIR)"
	@if not exist "$(CONFIG)" copy /y axtxt.ini "$(CONFIG)" >nul

# SPI をビルドしてから、C++ の単体テストと ABI の自動テストを実行する。
test: test-build test-run

test-build: all
	cd /d ..\tests && $(MAKE) /nologo ARCH=$(ARCH) OBJDIR="$(OBJDIR)" build

test-run:
	cd /d ..\tests && $(MAKE) /nologo ARCH=$(ARCH) PLUGIN="$(PLUGIN)" run

!IF "$(RUNSPX_DIR)" != ""
RUNSPX_ARG = -RunspxDirectory "$(RUNSPX_DIR)\."
!ENDIF

test-runspx: all
	@powershell.exe -NoProfile -NonInteractive -File ..\tests\RunspxTest.ps1 -Architecture $(ARCH) -PluginPath "$(PLUGIN)" $(RUNSPX_ARG)

package: $(PLUGIN) $(MD4C_LICENSE_SOURCE) $(LITEHTML)\LICENSE $(GUMBO)\LICENSE axtxt.ini ..\docs\axtxt.txt ..\LICENSE
	@powershell.exe -NoProfile -NonInteractive -Command " \
	    $$ErrorActionPreference = 'Stop'; \
	    $$fileVersion = [Diagnostics.FileVersionInfo]::GetVersionInfo((Resolve-Path -LiteralPath '$(PLUGIN)').Path); \
	    $$version = '{0}.{1}.{2}' -f $$fileVersion.FileMajorPart, $$fileVersion.FileMinorPart, $$fileVersion.FileBuildPart; \
	    $$output = New-Item -ItemType Directory -Path '$(DISTDIR)' -Force; \
	    $$zip = Join-Path $$output.FullName ('axtxt-' + $$version + '-$(ARCH).zip'); \
	    $$temporaryZip = Join-Path $$output.FullName ([Guid]::NewGuid().ToString() + '.zip'); \
	    try { \
	        Compress-Archive -LiteralPath '$(PLUGIN)', 'axtxt.ini', '..\docs\axtxt.txt', '..\LICENSE' -DestinationPath $$temporaryZip; \
        Add-Type -AssemblyName System.IO.Compression.FileSystem; \
        $$archive = [IO.Compression.ZipFile]::Open($$temporaryZip, [IO.Compression.ZipArchiveMode]::Update); \
        try { \
            [void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($$archive, (Resolve-Path -LiteralPath '$(MD4C_LICENSE_SOURCE)').Path, 'MD4C-LICENSE.md'); \
            [void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($$archive, (Resolve-Path -LiteralPath '$(LITEHTML)\LICENSE').Path, 'LITEHTML-LICENSE'); \
            [void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($$archive, (Resolve-Path -LiteralPath '$(GUMBO)\LICENSE').Path, 'GUMBO-LICENSE'); \
        } finally { $$archive.Dispose() }; \
	        if ([IO.File]::Exists($$zip)) { [IO.File]::Replace($$temporaryZip, $$zip, [NullString]::Value) } \
	        else { [IO.File]::Move($$temporaryZip, $$zip) } \
	    } finally { [IO.File]::Delete($$temporaryZip) }; \
	    Write-Output $$zip"

!INCLUDE litehtml.mak

clean:
	@if exist "$(OBJDIR)\html.obj" del /q "$(OBJDIR)\html.obj"
	@if exist "$(OBJDIR)\litehtml\*.obj" del /q "$(OBJDIR)\litehtml\*.obj"
	@if exist "$(OBJDIR)\gumbo\*.obj" del /q "$(OBJDIR)\gumbo\*.obj"
	@if exist "$(LITEHTML_LIB)" del /q "$(LITEHTML_LIB)"
	@if exist "$(GUMBO_LIB)" del /q "$(GUMBO_LIB)"
	@if exist "$(OBJDIR)\axtxt.obj" del /q "$(OBJDIR)\axtxt.obj"
	@if exist "$(OBJDIR)\settings.obj" del /q "$(OBJDIR)\settings.obj"
	@if exist "$(OBJDIR)\encoding.obj" del /q "$(OBJDIR)\encoding.obj"
	@if exist "$(OBJDIR)\layout.obj" del /q "$(OBJDIR)\layout.obj"
	@if exist "$(OBJDIR)\configuration.obj" del /q "$(OBJDIR)\configuration.obj"
	@if exist "$(OBJDIR)\preview.obj" del /q "$(OBJDIR)\preview.obj"
	@if exist "$(OBJDIR)\markdown.obj" del /q "$(OBJDIR)\markdown.obj"
	@if exist "$(OBJDIR)\md4c.obj" del /q "$(OBJDIR)\md4c.obj"
	@if exist "$(OBJDIR)\entity.obj" del /q "$(OBJDIR)\entity.obj"
	@if exist "$(PLUGIN)" del /q "$(PLUGIN)"
	@if exist "$(IMPLIB)" del /q "$(IMPLIB)"
	@if exist "$(EXPORTS)" del /q "$(EXPORTS)"
	@if exist "$(RESOURCE)" del /q "$(RESOURCE)"
	@if exist "$(OBJDIR)-tests\UnitTests.obj" del /q "$(OBJDIR)-tests\UnitTests.obj"
	@if exist "..\bin\$(ARCH)-tests\UnitTests.exe" del /q "..\bin\$(ARCH)-tests\UnitTests.exe"
