@echo off
set VCPKG_ROOT=C:\vcpkg
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
C:\vcpkg\vcpkg.exe install --vcpkg-root=C:\vcpkg --triplet x64-windows --x-install-root=C:\vcpkg-installed
