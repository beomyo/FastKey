#!/bin/sh
# 构建 FastKey.exe（需要 mingw-w64 gcc 与 windres）
set -e
cd "$(dirname "$0")"
CFLAGS="-Os -s -nostdlib -fno-ident -fno-asynchronous-unwind-tables -fno-unwind-tables -fno-stack-protector -fno-builtin -ffunction-sections -fdata-sections -municode -mwindows -e wWinMainCRTStartup -Wall -Wno-unused-function"
LDFLAGS="-Wl,--gc-sections -Wl,--nxcompat -Wl,--dynamicbase -Wl,--disable-auto-import -Wl,--disable-runtime-pseudo-reloc -Wl,--major-os-version,6 -Wl,--minor-os-version,1 -Wl,--major-subsystem-version,6 -Wl,--minor-subsystem-version,1"
LIBS="-luser32 -lkernel32 -lshell32 -lcomctl32 -lshlwapi -lcomdlg32 -lgdi32 -ladvapi32"
windres app.rc -O coff -o app_res.o
gcc $CFLAGS $LDFLAGS fastkey.c app_res.o -o ../dist/FastKey.exe $LIBS
ls -l ../dist/FastKey.exe
