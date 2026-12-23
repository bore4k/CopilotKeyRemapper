@echo off
rem Build on Windows. Needs 64-bit MinGW-w64 (gcc and windres) on PATH.
cd /d "%~dp0"
if not exist build mkdir build
pushd src
windres app.rc -O coff -o ..\build\app.o || (popd & exit /b 1)
popd
gcc -O2 -Wall -municode -mwindows -static -s src\CopilotKeyRemapper.c build\app.o -o build\CopilotKeyRemapper.exe -lcomctl32 -lshell32 -ladvapi32 -lgdi32 || exit /b 1
echo Built build\CopilotKeyRemapper.exe
