#!/bin/sh
# Builds the Windows plugin and installer. Output: out/VocalRoll-Setup.exe
set -e
cd "$(dirname "$0")"
DPF=$(realpath "${DPF:-DPF}")
mkdir -p out
g++ installer/make_stub.cpp -o out/make_stub && out/make_stub > out/stub.pyscript
make -C plugin vst3 WINDOWS=true CC=x86_64-w64-mingw32-gcc CXX=x86_64-w64-mingw32-g++ AR=x86_64-w64-mingw32-ar DPF="$DPF"
VST=$(realpath "$DPF/../bin/VocalRoll.vst3/Contents/x86_64-win/VocalRoll.vst3")
makensis -V2 -WX "-DOUT=$PWD/out/VocalRoll-Setup.exe" "-DVST=$VST" "-DSTUB=$PWD/out/stub.pyscript" installer/VocalRoll.nsi
