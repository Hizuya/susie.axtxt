OBJDIR = ..\obj
TESTDIR = $(OBJDIR)\tests
RUNNER = $(TESTDIR)\UnitTests.exe
CORE = $(OBJDIR)\settings.obj $(OBJDIR)\encoding.obj $(OBJDIR)\layout.obj $(OBJDIR)\markdown.obj $(OBJDIR)\md4c.obj $(OBJDIR)\entity.obj
CXXFLAGS = /nologo /c /W4 /WX /O2 /MT /EHsc

test: $(RUNNER)
	"$(RUNNER)"
	powershell.exe -NoProfile -File SmokeTest.ps1

$(TESTDIR)\UnitTests.obj: UnitTests.cpp ..\src\common.h Makefile
	@if not exist "$(TESTDIR)\." mkdir "$(TESTDIR)"
	cl $(CXXFLAGS) /Fo"$@" UnitTests.cpp

$(RUNNER): $(TESTDIR)\UnitTests.obj $(CORE) Makefile
	link /nologo /machine:x86 /out:"$@" "$(TESTDIR)\UnitTests.obj" $(CORE) kernel32.lib user32.lib dwrite.lib d2d1.lib ole32.lib windowscodecs.lib
