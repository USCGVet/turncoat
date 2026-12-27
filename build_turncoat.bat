@echo off
setlocal enabledelayedexpansion

echo ============================================================
echo   Building Turncoat (64-bit C++20 + AVX2 + DX11/DX12 + UDP)
echo   Targets: bin\turncoat.exe, bin\turncoat_dx12.exe, bin\turncoat_server.exe
echo ============================================================

set "VCVARS="
where cl >nul 2>nul
if !errorlevel! equ 0 goto :toolchain_ready
set "VSINSTALLER=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer"
if not exist "%VSINSTALLER%\vswhere.exe" goto :vswhere_done
pushd "%VSINSTALLER%"
for /f "usebackq tokens=*" %%I in (`.\vswhere.exe -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSINSTALL=%%I"
popd
if defined VSINSTALL if exist "%VSINSTALL%\VC\Auxiliary\Build\vcvarsall.bat" set "VCVARS=%VSINSTALL%\VC\Auxiliary\Build\vcvarsall.bat"
:vswhere_done
if not defined VCVARS set "VCVARS=%ProgramFiles(x86)%\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvarsall.bat"
if not exist "%VCVARS%" (
    echo [ERROR] MSVC x64 toolchain not found. Install Visual Studio 2022 Build Tools with the C++ workload.
    exit /b 1
)
call "%VCVARS%" x64 >nul
if !errorlevel! neq 0 (
    echo [ERROR] Failed to initialize MSVC x64 toolchain ^(exit=!errorlevel!^).
    exit /b 1
)
:toolchain_ready

set "ROOT=%~dp0"
if "%ROOT:~-1%"=="\" set "ROOT=%ROOT:~0,-1%"
set OBJ_CLIENT=%ROOT%\obj\client
set OBJ_DX12APP=%ROOT%\obj\client_dx12
set OBJ_SERVER=%ROOT%\obj\server
set BINDIR=%ROOT%\bin

if not exist "%OBJ_CLIENT%" mkdir "%OBJ_CLIENT%"
if not exist "%OBJ_DX12APP%" mkdir "%OBJ_DX12APP%"
if not exist "%OBJ_SERVER%" mkdir "%OBJ_SERVER%"
if not exist "%BINDIR%" mkdir "%BINDIR%"

set "SDK_DXC_DIR=%ProgramFiles(x86)%\Windows Kits\10\bin\10.0.26100.0\x64"
if defined WindowsSdkVerBinPath if exist "%WindowsSdkVerBinPath%x64\dxcompiler.dll" set "SDK_DXC_DIR=%WindowsSdkVerBinPath%x64"
if not exist "%BINDIR%\dxcompiler.dll" if exist "%SDK_DXC_DIR%\dxcompiler.dll" copy /Y "%SDK_DXC_DIR%\dxcompiler.dll" "%BINDIR%\" >nul
if not exist "%BINDIR%\dxil.dll" if exist "%SDK_DXC_DIR%\dxil.dll" copy /Y "%SDK_DXC_DIR%\dxil.dll" "%BINDIR%\" >nul

set "CLIENT_SOURCES=%OBJ_CLIENT%\sources.rsp"
set "SERVER_SOURCES=%OBJ_SERVER%\sources.rsp"
call :sources "%CLIENT_SOURCES%" assets ai sim render render\dx12 audio net ui config input app
call :sources "%SERVER_SOURCES%" assets ai sim net server

set "LIBS=d3d12.lib d3d11.lib dxgi.lib d3dcompiler.lib xaudio2.lib ws2_32.lib user32.lib gdi32.lib ole32.lib windowscodecs.lib mfplat.lib mfreadwrite.lib mfuuid.lib dinput8.lib dxguid.lib"

echo [1/3] Compiling Turncoat Client (turncoat.exe - DX11 default + --dx12 flag)...
cl /nologo /O2 /arch:AVX2 /std:c++20 /W4 /EHsc /bigobj /MT /MP /DNDEBUG ^
   /DWIN32_LEAN_AND_MEAN /DNOMINMAX /D_CRT_SECURE_NO_WARNINGS ^
   /I"%ROOT%\src" ^
   /Fo"%OBJ_CLIENT%\\" ^
   /Fe"%BINDIR%\turncoat.exe" ^
   "@%CLIENT_SOURCES%" ^
   /link /OPT:REF /OPT:ICF %LIBS%
if !errorlevel! neq 0 exit /b 1
echo [OK] Built "%BINDIR%\turncoat.exe"

echo [2/3] Linking Turncoat DX12 Client (turncoat_dx12.exe)...
cl /nologo /O2 /arch:AVX2 /std:c++20 /W4 /EHsc /bigobj /MT /DNDEBUG ^
   /DWIN32_LEAN_AND_MEAN /DNOMINMAX /D_CRT_SECURE_NO_WARNINGS /DTURNCOAT_DEFAULT_DX12=1 ^
   /I"%ROOT%\src" ^
   /Fo"%OBJ_DX12APP%\main_dx12.obj" /c "%ROOT%\src\app\main.cpp"
if !errorlevel! neq 0 exit /b 1
set "TEST_OBJS=%OBJ_CLIENT%\test_objects.rsp"
type nul > "%TEST_OBJS%"
for %%O in ("%OBJ_CLIENT%\*.obj") do (
    set "ONAME=%%~nO"
    if /I not "!ONAME!"=="main" if /I not "!ONAME:~0,5!"=="test_" echo "%%~fO">> "%TEST_OBJS%"
)
link /nologo /OPT:REF /OPT:ICF /OUT:"%BINDIR%\turncoat_dx12.exe" ^
   "%OBJ_DX12APP%\main_dx12.obj" "@%TEST_OBJS%" %LIBS%
if !errorlevel! neq 0 exit /b 1
echo [OK] Built "%BINDIR%\turncoat_dx12.exe"

echo [3/3] Compiling Turncoat Dedicated Server (turncoat_server.exe)...
cl /nologo /O2 /arch:AVX2 /std:c++20 /W4 /EHsc /bigobj /MT /MP /DNDEBUG ^
   /DWIN32_LEAN_AND_MEAN /DNOMINMAX /D_CRT_SECURE_NO_WARNINGS /DTURNCOAT_SERVER=1 ^
   /I"%ROOT%\src" ^
   /Fo"%OBJ_SERVER%\\" ^
   /Fe"%BINDIR%\turncoat_server.exe" ^
   "@%SERVER_SOURCES%" ^
   /link /OPT:REF /OPT:ICF ws2_32.lib ole32.lib
if !errorlevel! neq 0 exit /b 1
echo [OK] Built "%BINDIR%\turncoat_server.exe"
exit /b 0

:sources
set "RSP=%~1"
type nul > "%RSP%"
shift
:next_dir
if "%~1"=="" exit /b 0
for %%F in ("%ROOT%\src\%~1\*.cpp") do (
    set "NAME=%%~nF"
    if /I not "!NAME:~0,5!"=="test_" echo "%%~fF">> "%RSP%"
)
shift
goto :next_dir
