@echo off
setlocal
REM ---------------------------------------------------------------
REM SnapDiff - one-shot build (MSVC, static CRT, no deps)
REM ---------------------------------------------------------------
set "VSDIR=C:\Program Files\Microsoft Visual Studio\18\Community"
if not exist "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" (
  for /f "usebackq tokens=*" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -property installationPath`) do set "VSDIR=%%i"
)
call "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 (
  echo [!] Visual Studio C++ build tools not found.
  exit /b 1
)

if not exist build mkdir build
pushd build

rc /nologo /fo app.res ..\res\app.rc
if errorlevel 1 (
  echo [!] resource compile failed
  popd
  exit /b 1
)

cl /nologo /std:c++17 /O2 /MT /EHsc /W3 /utf-8 /permissive- /DUNICODE /D_UNICODE /DWIN32_LEAN_AND_MEAN /DNOMINMAX /D_CRT_SECURE_NO_WARNINGS ^
   /I..\src ^
   ..\src\main.cpp ..\src\ui.cpp ..\src\scanner.cpp ..\src\snapshot.cpp ..\src\diff.cpp app.res ^
   /Fe:SnapDiff.exe ^
   /link /SUBSYSTEM:WINDOWS /MANIFEST:NO /OPT:REF /OPT:ICF ^
   d2d1.lib dwrite.lib dwmapi.lib shell32.lib shlwapi.lib advapi32.lib ole32.lib comdlg32.lib user32.lib gdi32.lib ntdll.lib

popd
if exist build\SnapDiff.exe (
  echo.
  echo [+] built: %CD%\build\SnapDiff.exe
) else (
  echo [!] build failed
  exit /b 1
)
