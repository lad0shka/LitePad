@echo off
rem Builds build\LitePad.exe.
rem   build.bat        the program
rem   build.bat test   also the checks (hidden window, own folder; no clipboard, no registry), and runs them
rem   build.bat own    as test, but takes the objects of the sources in src from the last build (nothing there changed)
setlocal enabledelayedexpansion
cd /d "%~dp0"
set B=build
if not exist %B%\o mkdir %B%\o
if not exist %B%\t mkdir %B%\t
where cl >nul 2>nul
if errorlevel 1 (
    for /f "usebackq delims=" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -property installationPath`) do set VSDIR=%%i
    call "!VSDIR!\VC\Auxiliary\Build\vcvars64.bat" >nul
)
if not exist %B%\glass_comp_ps.h (
    fxc /nologo /O3 /T vs_4_0 /E vs_main /Fh %B%\shader_vs.h /Vn g_vs src\shaders.hlsl >nul || exit /b 1
    fxc /nologo /O3 /T ps_4_0 /E ps_main /Fh %B%\shader_ps.h /Vn g_ps src\shaders.hlsl >nul || exit /b 1
    fxc /nologo /O3 /T vs_4_0 /E vs_glass /Fh %B%\glass_vs.h /Vn g_glass_vs src\glass.hlsl >nul || exit /b 1
    fxc /nologo /O3 /T ps_4_0 /E ps_kawase_down /Fh %B%\glass_down_ps.h /Vn g_glass_down_ps src\glass.hlsl >nul || exit /b 1
    fxc /nologo /O3 /T ps_4_0 /E ps_kawase_up /Fh %B%\glass_up_ps.h /Vn g_glass_up_ps src\glass.hlsl >nul || exit /b 1
    fxc /nologo /O3 /T ps_4_0 /E ps_glass_comp /Fh %B%\glass_comp_ps.h /Vn g_glass_comp_ps src\glass.hlsl >nul || exit /b 1
)
set CF=/nologo /std:c++17 /O2 /W4 /EHsc /GR- /GL /MT /MP /utf-8 /DUNICODE /D_UNICODE /DWIN32_LEAN_AND_MEAN /DNOMINMAX /DTERM_STATIC /I%B% /Iapp /Isrc /Isrc\modules\code /Isrc\modules\terminal /Isrc\modules\data
set M=src\modules
set SHARED=src\render.cpp src\text.cpp src\glass.cpp src\app_backdrop.cpp src\core.cpp src\text_search.cpp src\file_query.cpp
for %%f in (syntax syntax_lang text_doc text_file text_diff diff_view editor_theme_builtin) do set SHARED=!SHARED! %M%\code\%%f.cpp
for %%f in (vt conpty term_config) do set SHARED=!SHARED! %M%\terminal\%%f.cpp
set OWN=
for %%f in (theme ui editor panels files console cells md input) do set OWN=!OWN! app\ta_%%f.cpp
set LIBS=user32.lib gdi32.lib d3d11.lib dxgi.lib dcomp.lib dwrite.lib d2d1.lib dwmapi.lib shell32.lib ole32.lib uuid.lib advapi32.lib comdlg32.lib crypt32.lib oleaut32.lib imm32.lib runtimeobject.lib
set WHAT=%OWN% %SHARED%
if /i "%1"=="own" (set WHAT=%OWN%) else del /q %B%\o\*.obj %B%\t\*.obj 2>nul
rc /nologo /fo %B%\res.res res.rc || exit /b 1
cl %CF% /c %WHAT% /Fo%B%\o\ || exit /b 1
cl %CF% /c app\ta_main.cpp /Fo%B%\t\main.obj || exit /b 1
rem A program that is running keeps its file: it gets another name and is deleted by a later build.
del /q %B%\LitePad.old*.exe 2>nul
if exist %B%\LitePad.exe del /q %B%\LitePad.exe 2>nul
if exist %B%\LitePad.exe ren %B%\LitePad.exe LitePad.old%RANDOM%.exe
link /nologo /LTCG /OPT:REF /OPT:ICF /SUBSYSTEM:WINDOWS /MANIFEST:NO /OUT:%B%\LitePad.exe %B%\o\*.obj %B%\t\main.obj %B%\res.res %LIBS% || exit /b 1
if "%1"=="" exit /b 0
cl %CF% /DTA_CHECK /c app\ta_main.cpp /Fo%B%\t\cmain.obj || exit /b 1
cl %CF% /DTA_CHECK /c app\ta_check.cpp /Fo%B%\t\check.obj || exit /b 1
link /nologo /LTCG /OPT:REF /OPT:ICF /SUBSYSTEM:WINDOWS /MANIFEST:NO /MAP:%B%\check.map /OUT:%B%\LitePad_check.exe %B%\o\*.obj %B%\t\cmain.obj %B%\t\check.obj %B%\res.res %LIBS% windowscodecs.lib || exit /b 1
start /wait "" %B%\LitePad_check.exe --selftest %B%\check.txt
type %B%\check.txt
findstr /b /c:"ALL CHECKS PASSED" %B%\check.txt >nul
