#!/bin/sh
# Builds everything for Windows into out/:
#   VocalRoll-Setup.exe    the installer
#   VocalRoll-update.zip   what the plugin's own updater downloads
set -e
cd "$(dirname "$0")"
DPF=$(realpath "${DPF:-DPF}")
VERSION=$(sed -n 's/^#define VR_VERSION "\(.*\)"$/\1/p' plugin/Version.h)
CXX=x86_64-w64-mingw32-g++
rm -rf out && mkdir -p out/update
g++ installer/make_stub.cpp -o out/make_stub && out/make_stub > "out/update/VocalRoll Apply.pyscript"
make -C plugin vst3 WINDOWS=true CC=x86_64-w64-mingw32-gcc CXX=$CXX AR=x86_64-w64-mingw32-ar DPF="$DPF"
cp "$DPF/../bin/VocalRoll.vst3/Contents/x86_64-win/VocalRoll.vst3" out/update/core.dll
$CXX -O2 -std=gnu++11 -Wall -shared -static -s -I"$DPF/distrho/src" -I"$DPF/distrho" loader/Loader.cpp -o out/VocalRoll.vst3 -lshell32
$CXX -O2 -std=gnu++11 -Wall -mwindows -static -s loader/Restart.cpp -o out/update/VocalRoll-restart.exe -lshell32
cp fl/device_VocalRoll.py out/update/
(cd out/update && zip -q -9 ../VocalRoll-update.zip ./*)
makensis -V2 -WX "-DVERSION=$VERSION" "-DOUT=$PWD/out/VocalRoll-Setup.exe" installer/VocalRoll.nsi
echo "Built VocalRoll $VERSION"
