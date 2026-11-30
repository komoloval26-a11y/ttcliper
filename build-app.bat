@echo off
rem Configure + build TiktokCliper against a no-space vcpkg install root.
set VCPKG_ROOT=C:\vcpkg
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat"

rem Source root = directory containing this script (no trailing backslash).
set "SRC=%~dp0"
if "%SRC:~-1%"=="\" set "SRC=%SRC:~0,-1%"
set "BUILD=C:\tiktokcliper-build"

cmake -S "%SRC%" -B "%BUILD%" -G "Visual Studio 17 2022" -A x64 ^
  -DCMAKE_TOOLCHAIN_FILE="C:\vcpkg\scripts\buildsystems\vcpkg.cmake" ^
  -DVCPKG_TARGET_TRIPLET=x64-windows ^
  -DVCPKG_INSTALLED_DIR=C:\vcpkg-installed ^
  -DVCPKG_MANIFEST_MODE=ON ^
  -DCMAKE_BUILD_TYPE=Release || exit /b 1

cmake --build "%BUILD%" --config Release -- /m || exit /b 1
echo BUILD_OK
