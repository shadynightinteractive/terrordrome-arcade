#!/bin/sh
# TERRORDROME ARCADE build (llvm-mingw, i686).  SDL3: the SDL3-devel-*-mingw package.
set -e
CC=${CC:-i686-w64-mingw32-clang}
CXX=${CXX:-i686-w64-mingw32-clang++}
SDL=${SDL:-../sdl/SDL3/i686-w64-mingw32}
mkdir -p build build/obj build/fx
${WINDRES:-i686-w64-mingw32-windres} rsrc/arcade.rc -O coff -o build/arcade_res.o
# ReShade's effect compiler (for CRT Royale): built once
for f in fx/*.cpp; do
    o=build/fx/$(basename $f .cpp).o
    [ -f $o ] && [ $o -nt $f ] || $CXX -std=c++20 -O1 -c $f -o $o
done
$CXX -std=c++20 -O2 -Iinclude -c src/royale.cpp -o build/obj/royale.o
(cd build/obj && $CC -std=gnu23 -g -O2 -fwrapv -fno-strict-aliasing -Wno-switch -I../../include -I../../$SDL/include -c ../../src/*.c)
$CXX -g -mwindows build/obj/*.o build/fx/*.o build/arcade_res.o -static-libstdc++ -Wl,-Bstatic -lunwind -Wl,-Bdynamic \
    -o build/Terrordrome_Arcade.exe -Wl,--large-address-aware -Wl,-Map,build/Terrordrome_Arcade.map -L$SDL/lib -lSDL3 -ld3d11 -ldxgi -ldxguid -luuid \
    -lmfplat -lmfreadwrite -lmfuuid -lole32 -loleaut32 -lwsock32 -lwinmm -lpsapi
# keep the debug copy (crash_log offsets -> source lines: llvm-addr2line -f -e build/Terrordrome_Arcade.dbg.exe 0x400000+offset)
cp build/Terrordrome_Arcade.exe build/Terrordrome_Arcade.dbg.exe
${OBJCOPY:-llvm-objcopy} --strip-debug build/Terrordrome_Arcade.exe
# Install.exe (installer/install.c): carries our own files (tools/make_payload.py -> build/payload.bin: the game
# program, SDL3.dll, arcade_art, shaders ... from the folder above _source_code) and takes the original game's
# files out of the player's Terrordrome_2_10_3.exe.  The download is Install.exe + README.txt + original/README.txt.
python tools/make_payload.py
${WINDRES:-i686-w64-mingw32-windres} -I installer -I rsrc -I build installer/install.rc -O coff -o build/install_res.o
$CC -O2 -Wall -mwindows installer/install.c build/install_res.o -o build/Install.exe -lcabinet -lbcrypt -lcomctl32 -lcomdlg32 -lshell32
