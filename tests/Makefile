!IFNDEF ARCH
ARCH = x86
!ENDIF

!IF "$(ARCH)" == "x86"
PLUGIN_EXT = spi
!ELSEIF "$(ARCH)" == "x64"
PLUGIN_EXT = sph
!ELSE
!ERROR ARCH must be x86 or x64.
!ENDIF

OBJDIR = ..\obj\$(ARCH)
PLUGIN = ..\bin\$(ARCH)\axtxt.$(PLUGIN_EXT)
TESTOBJDIR = $(OBJDIR)-tests
TESTBINDIR = ..\bin\$(ARCH)-tests
RUNNER = $(TESTBINDIR)\UnitTests.exe
CORE = $(OBJDIR)\html.obj $(OBJDIR)\litehtml\litehtml.lib $(OBJDIR)\gumbo\gumbo.lib $(OBJDIR)\settings.obj $(OBJDIR)\encoding.obj $(OBJDIR)\layout.obj $(OBJDIR)\markdown.obj $(OBJDIR)\md4c.obj $(OBJDIR)\entity.obj
CXXFLAGS = /nologo /c /W4 /WX /O2 /MT /EHsc /std:c++17

test: build run

build: $(RUNNER)

run:
	"$(RUNNER)"
	powershell.exe -NoProfile -File SmokeTest.ps1 -Architecture $(ARCH) -PluginPath "$(PLUGIN)"

$(TESTOBJDIR)\UnitTests.obj: UnitTests.cpp ..\src\common.h Makefile
	@if not exist "$(TESTOBJDIR)\." mkdir "$(TESTOBJDIR)"
	cl $(CXXFLAGS) /Fo"$@" UnitTests.cpp

$(RUNNER): $(TESTOBJDIR)\UnitTests.obj $(CORE) Makefile
	@if not exist "$(TESTBINDIR)\." mkdir "$(TESTBINDIR)"
	link /nologo /machine:$(ARCH) /out:"$@" "$(TESTOBJDIR)\UnitTests.obj" $(CORE) kernel32.lib user32.lib dwrite.lib d2d1.lib ole32.lib windowscodecs.lib
