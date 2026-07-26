@echo off
setlocal
chcp 65001 >nul

set "ROOT=%~dp0"
set "BIN=%ROOT%build_tools\mingw64\bin"
set "CXX=%BIN%\g++.exe"
set "WINDRES=%BIN%\windres.exe"
set "RESOURCE_OBJ=%ROOT%crosshair_build_res.o"

if not exist "%CXX%" (
    echo [错误] 找不到内置编译器: %CXX%
    exit /b 1
)

echo [1/4] 关闭正在运行的旧版本...
taskkill /F /IM crosshair.exe >nul 2>nul

echo [2/4] 编译图标资源...
"%WINDRES%" "%ROOT%crosshair.rc" -o "%RESOURCE_OBJ%"
if errorlevel 1 exit /b 1

echo [3/4] 编译 Release 版本...
"%CXX%" -std=c++17 -O2 -ffunction-sections -fdata-sections ^
    -static -static-libgcc -static-libstdc++ -mwindows ^
    "%ROOT%crosshair.cpp" "%ROOT%ui_shell.cpp" "%ROOT%image_analysis.cpp" "%ROOT%preset_store.cpp" "%RESOURCE_OBJ%" "-Wl,--gc-sections" ^
    -lgdiplus -lmsimg32 -lshell32 -luser32 -lgdi32 -lcomctl32 -ldwmapi -lshlwapi ^
    -o "%ROOT%crosshair.exe"
set "RESULT=%ERRORLEVEL%"
del /Q "%RESOURCE_OBJ%" >nul 2>nul
if not "%RESULT%"=="0" exit /b %RESULT%

echo [4/4] 编译成功，启动程序...
start "" "%ROOT%crosshair.exe"
endlocal
