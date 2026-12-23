#!/bin/sh
# Cross-compile on Linux. Needs: gcc-mingw-w64-x86-64
set -e
cd "$(dirname "$0")"
T=x86_64-w64-mingw32
mkdir -p build
(cd src && $T-windres app.rc -O coff -o ../build/app.o)
$T-gcc -O2 -Wall -municode -mwindows -static -s src/CopilotKeyRemapper.c build/app.o \
  -o build/CopilotKeyRemapper.exe -lcomctl32 -lshell32 -ladvapi32 -lgdi32
$T-gcc -O2 -Wall -static -s tests/test.c -o build/test.exe -lshell32
echo "Built build/CopilotKeyRemapper.exe"
