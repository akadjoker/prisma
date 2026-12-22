#!/bin/sh
# Packs the tests and tutorials of a Windows build into a zip to run on a Windows machine.
# BUILD is the build folder (default build-windows), DXC_WINDOWS the folder with
# dxcompiler.dll and dxil.dll, DXC_LICENSES the folder with their licence files.
set -e
root=$(cd "$(dirname "$0")/.." && pwd)
build=${BUILD:-$root/build-windows}
dxc=${DXC_WINDOWS:-$HOME/tools/dxc-windows/x64}
licenses=${DXC_LICENSES:-$dxc}
name=prisma-test-win64
stage=$build/$name
rm -rf "$stage" "$build/$name.zip"
mkdir -p "$stage"
cp "$build"/tests/test_free_ranges.exe "$build"/tests/test_null_driver.exe \
   "$build"/tests/test_hlsl.exe "$build"/examples/tutorials/tutorial_*.exe "$stage/"
cp "$dxc/dxcompiler.dll" "$dxc/dxil.dll" "$stage/"
cp "$licenses"/LICENSE*.txt "$stage/"
cp "$root/LICENSE" "$stage/LICENSE-prisma.txt"
cp "$root/external/SPIRV-Cross/LICENSE" "$stage/LICENSE-SPIRV-Cross.txt"
for file in run.bat README.txt; do
    sed 's/$/\r/' "$root/tools/windows-test/$file" > "$stage/$file"
done
(cd "$build" && zip -r -q "$name.zip" "$name")
unzip -l "$build/$name.zip"
