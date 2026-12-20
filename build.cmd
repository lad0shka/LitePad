@echo off
setlocal

if not exist build mkdir build

call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
if errorlevel 1 (
    if exist "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" (
        call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
    ) else if exist "C:\Program Files\Microsoft Visual Studio\2022\Professional\VC\Auxiliary\Build\vcvars64.bat" (
        call "C:\Program Files\Microsoft Visual Studio\2022\Professional\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
    ) else (
        echo [ERROR] Visual Studio 2022 Build Tools not found.
        exit /b 1
    )
)

rc /nologo /c65001 /I src /fo build\LitePad.res src\resource.rc
if errorlevel 1 exit /b 1

cl /nologo /std:c++20 /O2 /utf-8 /EHsc /MT /DUNICODE /D_UNICODE /DNOMINMAX /W3 ^
    /I src ^
    /Fe:build\LitePad.exe ^
    /Fo:build\ ^
    src\main.cpp src\Syntax.cpp src\FileIO.cpp src\FileAssoc.cpp src\Theme.cpp src\SettingsStore.cpp src\ColorLiterals.cpp src\ColorPickerPopup.cpp src\engine\TextBuffer.cpp src\engine\GpuEditorView.cpp ^
    build\LitePad.res ^
    user32.lib gdi32.lib msimg32.lib d2d1.lib dwrite.lib advapi32.lib comdlg32.lib comctl32.lib shell32.lib dwmapi.lib uxtheme.lib ole32.lib ^
    /link /SUBSYSTEM:WINDOWS /OPT:REF /OPT:ICF /MANIFEST:EMBED /MANIFESTINPUT:src\LitePad.manifest

if errorlevel 1 (
    echo [ERROR] Build failed.
    exit /b 1
)

echo [OK] Built build\LitePad.exe
endlocal
