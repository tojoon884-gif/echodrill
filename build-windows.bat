@echo off
rem Build EchoDrill on a Windows PC.
rem Needs: Visual Studio 2022 ("Desktop development with C++"), and Qt 6.5 or later for
rem MSVC 2022 64-bit with the Qt Multimedia, Qt Network, and (optionally) Qt Speech modules (Qt Online Installer).
rem Set QTDIR to your Qt folder if it is not the one below.

if "%QTDIR%"=="" set QTDIR=C:\Qt\6.8.3\msvc2022_64

cmake -B build-win -G "Visual Studio 17 2022" -A x64 -DCMAKE_PREFIX_PATH="%QTDIR%" || goto :fail
cmake --build build-win --config Release || goto :fail
cmake --install build-win --config Release --prefix dist\EchoDrill || goto :fail

echo.
echo Done. Run dist\EchoDrill\bin\echodrill.exe
echo Copy the whole dist\EchoDrill folder to use it on another PC.
exit /b 0

:fail
echo.
echo Build failed. Check that QTDIR points to your Qt folder: %QTDIR%
exit /b 1
