#!/usr/bin/env bash
# Builds Warpline for the MPC Sample (aarch64 Linux, glibc 2.31) and packages it for Melodee.
#
#   pip install ziglang==0.13.0
#   tools/build_mpc_sample.sh            # -> dist/Warpline-<version>-mpc-sample.zip
#   ARM32=1 tools/build_mpc_sample.sh    # also builds the 32-bit ARM library (MPC Live / X standalone), for the full folder
#
# This is the same compiler, target and flags as inMusic's SDK build (tools/build.py: zig c++, glibc 2.31,
# cortex-a55), so the .so loads wherever the SDK's builds do. Part of Warpline. GPLv3 (see LICENSE).
set -euo pipefail
cd "$(dirname "$0")/.."

ZIG="${ZIG:-python3 -m ziglang}"
VERSION=$(python3 -c "import json;print(json.load(open('plugin.json'))['version'])")
FOLDER="CLVRKE - VST - Warpline"
OUT="build/mpc/$FOLDER"
rm -rf "build/mpc" && mkdir -p "$OUT/VST" dist

INCLUDES=$(python3 - <<'PY'
import json
print(' '.join('-I' + d for d in json.load(open('build-extra.json'))['includeDirs']))
PY
)
COMMON="-std=c++17 -O2 -fPIC -shared -fvisibility=hidden -fvisibility-inlines-hidden -ffunction-sections -fdata-sections -w \
  -Isrc -Idesktop/sdk $INCLUDES -Wl,--gc-sections -Wl,-s -Wl,--version-script=tools/exports.map"

echo "== arm64 (MPC Sample)"
$ZIG c++ $COMMON -target aarch64-linux-gnu.2.31 -mcpu=cortex_a55 -o "$OUT/VST/warpline-arm64.so" src/*.cpp -lpthread

if [ "${ARM32:-0}" = "1" ]; then
  echo "== arm32 (older MPC standalone)"
  $ZIG c++ $COMMON -target arm-linux-gnueabihf.2.31 -mcpu=cortex_a17 -o "$OUT/VST/warpline-arm32.so" src/*.cpp -lpthread \
    || { echo "warning: the 32-bit build failed; the package has the 64-bit library only"; rm -f "$OUT/VST/warpline-arm32.so"; }
fi

# plugin.json: the repository's, minus the file32 entry when no 32-bit library was built.
python3 - "$OUT" <<'PY'
import json, os, sys
out = sys.argv[1]
m = json.load(open('plugin.json'))
if not os.path.exists(os.path.join(out, 'VST', 'warpline-arm32.so')):
    m.pop('file32', None)
json.dump(m, open(os.path.join(out, 'plugin.json'), 'w'), indent=2)
PY
cp -r Content "$OUT/Content"
# 1.8: the factory library of the package is fitted to the CPU budget (same names, lighter where needed).
${HOSTCXX:-c++} -std=c++17 -O1 -Isrc -Ivital/third_party tools/adapt_library.cpp -o build/adapt_library
build/adapt_library "$OUT/Content"
cp LICENSE "$OUT/LICENSE"

NAME="Warpline-${VERSION}-mpc-sample.zip"
rm -f "dist/$NAME"
( cd build/mpc && zip -qr "../../dist/$NAME" "$FOLDER" )
echo "== built dist/$NAME"
file "$OUT/VST/warpline-arm64.so" || true
