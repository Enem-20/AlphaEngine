@echo off
setlocal EnableExtensions DisableDelayedExpansion
set "ALPHA_PRESET=%~1"
if not defined ALPHA_PRESET set "ALPHA_PRESET=dev"
if not "%~2"=="" goto :usage
pushd "%~dp0" || exit /b 1
call :build
set "result=%errorlevel%"
popd
exit /b %result%

:usage
echo Usage: bootstrap.cmd [workflow-preset] 1>&2
exit /b 2

:build
set "ps=%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe"
"%ps%" -NoProfile -NonInteractive -Command ^
    "if ($env:ALPHA_PRESET -cnotmatch '^[a-z0-9][a-z0-9_-]*$') { exit 1 }"
if not "%errorlevel%"=="0" goto :usage

for %%C in (cmake.exe) do set "ALPHA_CMAKE=%%~$PATH:C"
if defined ALPHA_CMAKE (
    "%ps%" -NoProfile -NonInteractive -Command ^
        "$first=@(& $env:ALPHA_CMAKE --version)[0];" ^
        "if ($first -match '^cmake version (\d+\.\d+\.\d+)' -and [version]$Matches[1] -ge [version]'3.28.0') { exit 0 }; exit 1"
    if not errorlevel 1 goto :run
)

set "tools=%CD%\build\tools\windows"
set "package=cmake-4.2.0-windows-x86_64"
set "ALPHA_CMAKE=%tools%\%package%\bin\cmake.exe"
if exist "%ALPHA_CMAKE%" goto :run
if exist "%tools%\%package%" (
    echo Incomplete CMake installation in "%tools%\%package%" 1>&2
    exit /b 1
)

set "stage=%tools%\cmake-%random%-%random%"
mkdir "%stage%" || exit /b 1
call :download
set "result=%errorlevel%"
rmdir /s /q "%stage%"
if not "%result%"=="0" exit /b %result%

:run
for %%C in ("%ALPHA_CMAKE%") do set "PATH=%%~dpC;%PATH%"
"%ALPHA_CMAKE%" -P cmake/scripts/superbuild/PreparePresets.cmake
if not "%errorlevel%"=="0" exit /b %errorlevel%
"%ALPHA_CMAKE%" --workflow --preset "%ALPHA_PRESET%"
exit /b %errorlevel%

:download
echo Downloading %package%.zip
set "ALPHA_ARCHIVE=%stage%\%package%.zip"
"%SystemRoot%\System32\curl.exe" --fail --location --retry 2 --proto "=https" ^
    --output "%ALPHA_ARCHIVE%" "https://github.com/Kitware/CMake/releases/download/v4.2.0/%package%.zip" || exit /b 1
"%ps%" -NoProfile -NonInteractive -Command ^
    "$hash=(Get-FileHash -LiteralPath $env:ALPHA_ARCHIVE -Algorithm SHA256).Hash;" ^
    "if ($hash -ne 'cf35a516c4f5f4646b301e51c8e24b168cc012c3b1453b8f675303b54eb0ef45') { throw 'CMake SHA-256 mismatch' }"
if not "%errorlevel%"=="0" exit /b 1
"%SystemRoot%\System32\tar.exe" -xf "%ALPHA_ARCHIVE%" -C "%stage%" || exit /b 1
if not exist "%stage%\%package%\bin\cmake.exe" exit /b 1
move "%stage%\%package%" "%tools%\%package%" >nul || exit /b 1
exit /b 0
