BINDIR = ..\bin
OBJDIR = ..\obj
DISTDIR = ..\out
PLUGIN = $(BINDIR)\axtxt.spi
CONFIG = $(BINDIR)\axtxt.ini
MD4C_DIR = vendor\md4c
MD4C_SRC = $(MD4C_DIR)\src
MD4C_LICENSE = $(BINDIR)\MD4C-LICENSE.md
OBJECTS = $(OBJDIR)\axtxt.obj $(OBJDIR)\settings.obj $(OBJDIR)\encoding.obj $(OBJDIR)\layout.obj $(OBJDIR)\configuration.obj $(OBJDIR)\preview.obj $(OBJDIR)\markdown.obj $(OBJDIR)\md4c.obj $(OBJDIR)\entity.obj
RESOURCE = $(OBJDIR)\axtxt.res
IMPLIB = $(OBJDIR)\axtxt.lib
EXPORTS = $(OBJDIR)\axtxt.exp
CXXFLAGS = /nologo /c /W4 /WX /O2 /MT /EHsc

all: $(PLUGIN) $(CONFIG) $(MD4C_LICENSE)

$(OBJDIR)\axtxt.obj: axtxt.cpp common.h configuration.h resource.h Makefile
	@if not exist "$(OBJDIR)\." mkdir "$(OBJDIR)"
	cl $(CXXFLAGS) /Fo"$@" axtxt.cpp

$(OBJDIR)\settings.obj: settings.cpp common.h Makefile
	@if not exist "$(OBJDIR)\." mkdir "$(OBJDIR)"
	cl $(CXXFLAGS) /Fo"$@" settings.cpp

$(OBJDIR)\encoding.obj: encoding.cpp common.h Makefile
	@if not exist "$(OBJDIR)\." mkdir "$(OBJDIR)"
	cl $(CXXFLAGS) /Fo"$@" encoding.cpp

$(OBJDIR)\layout.obj: layout.cpp layout.h common.h Makefile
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
	cl /nologo /c /TC /W3 /WX /O2 /MT /Dinline=__inline /DMD4C_USE_UTF16 /Fo"$@" $(MD4C_SRC)\md4c.c

$(OBJDIR)\entity.obj: $(MD4C_SRC)\entity.c $(MD4C_SRC)\entity.h Makefile
	cl /nologo /c /TC /W3 /WX /O2 /MT /Fo"$@" $(MD4C_SRC)\entity.c

$(RESOURCE): axtxt.rc resource.h preview-rashomon.txt Makefile
	@if not exist "$(OBJDIR)\." mkdir "$(OBJDIR)"
	rc /nologo /fo"$@" axtxt.rc

$(PLUGIN): $(OBJECTS) $(RESOURCE) axtxt.def Makefile
	@if not exist "$(BINDIR)\." mkdir "$(BINDIR)"
	link /nologo /dll /machine:x86 /manifest:embed /def:axtxt.def /out:"$@" /implib:"$(IMPLIB)" $(OBJECTS) "$(RESOURCE)" kernel32.lib user32.lib gdi32.lib comctl32.lib comdlg32.lib shell32.lib version.lib dwrite.lib d2d1.lib ole32.lib windowscodecs.lib

$(MD4C_LICENSE): $(MD4C_DIR)\LICENSE.md
	@if not exist "$(BINDIR)\." mkdir "$(BINDIR)"
	@copy /y "$(MD4C_DIR)\LICENSE.md" "$@" >nul

$(CONFIG): axtxt.ini
	@if not exist "$(BINDIR)\." mkdir "$(BINDIR)"
	@if not exist "$(CONFIG)" copy /y axtxt.ini "$(CONFIG)" >nul

# SPI をビルドしてから、C++ の単体テストと ABI の自動テストを実行する。
test: all
	cd /d ..\tests && $(MAKE) /nologo test

package: $(PLUGIN) $(MD4C_LICENSE) axtxt.ini ..\docs\axtxt.txt ..\LICENSE
	@powershell.exe -NoProfile -NonInteractive -Command " \
	    $$ErrorActionPreference = 'Stop'; \
	    $$fileVersion = [Diagnostics.FileVersionInfo]::GetVersionInfo((Resolve-Path -LiteralPath '$(PLUGIN)').Path); \
	    $$version = '{0}.{1}.{2}' -f $$fileVersion.FileMajorPart, $$fileVersion.FileMinorPart, $$fileVersion.FileBuildPart; \
	    $$output = New-Item -ItemType Directory -Path '$(DISTDIR)' -Force; \
	    $$zip = Join-Path $$output.FullName ('axtxt-' + $$version + '-x86.zip'); \
	    $$temporaryZip = Join-Path $$output.FullName ([Guid]::NewGuid().ToString() + '.zip'); \
	    try { \
	        Compress-Archive -LiteralPath '$(PLUGIN)', 'axtxt.ini', '..\docs\axtxt.txt', '..\LICENSE', '$(MD4C_LICENSE)' -DestinationPath $$temporaryZip; \
	        if ([IO.File]::Exists($$zip)) { [IO.File]::Replace($$temporaryZip, $$zip, [NullString]::Value) } \
	        else { [IO.File]::Move($$temporaryZip, $$zip) } \
	    } finally { [IO.File]::Delete($$temporaryZip) }; \
	    Write-Output $$zip"

clean:
	@if exist "$(OBJDIR)\axtxt.obj" del /q "$(OBJDIR)\axtxt.obj"
	@if exist "$(OBJDIR)\settings.obj" del /q "$(OBJDIR)\settings.obj"
	@if exist "$(OBJDIR)\encoding.obj" del /q "$(OBJDIR)\encoding.obj"
	@if exist "$(OBJDIR)\layout.obj" del /q "$(OBJDIR)\layout.obj"
	@if exist "$(OBJDIR)\configuration.obj" del /q "$(OBJDIR)\configuration.obj"
	@if exist "$(OBJDIR)\preview.obj" del /q "$(OBJDIR)\preview.obj"
	@if exist "$(OBJDIR)\markdown.obj" del /q "$(OBJDIR)\markdown.obj"
	@if exist "$(OBJDIR)\md4c.obj" del /q "$(OBJDIR)\md4c.obj"
	@if exist "$(OBJDIR)\entity.obj" del /q "$(OBJDIR)\entity.obj"
	@if exist "$(MD4C_LICENSE)" del /q "$(MD4C_LICENSE)"
	@if exist "$(PLUGIN)" del /q "$(PLUGIN)"
	@if exist "$(IMPLIB)" del /q "$(IMPLIB)"
	@if exist "$(EXPORTS)" del /q "$(EXPORTS)"
	@if exist "$(RESOURCE)" del /q "$(RESOURCE)"
	@if exist "$(OBJDIR)\tests\UnitTests.obj" del /q "$(OBJDIR)\tests\UnitTests.obj"
	@if exist "$(OBJDIR)\tests\UnitTests.exe" del /q "$(OBJDIR)\tests\UnitTests.exe"
