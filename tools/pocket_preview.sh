#!/usr/bin/env bash
# Warpline Pocket without an MPC: builds Warpline for this computer (Linux or macOS), then draws its screen with the
# Sample Plugin SDK's preview tool and walks the menus, writing one PNG per step into build/pocket-preview/.
#   tools/pocket_preview.sh
# Needs: g++ or clang++, git, make. The first build takes several minutes (the Vital engine is big).
set -euo pipefail
cd "$(dirname "$0")/.."
CXX="${CXX:-c++}"
B=build/native; mkdir -p "$B" build/tools
INCLUDES=$(python3 -c "import json;print(' '.join('-I'+d for d in json.load(open('build-extra.json'))['includeDirs']))")
FLAGS="-std=c++17 -O1 -fPIC -w -Isrc -Idesktop/sdk $INCLUDES"
pids=()
for f in src/*.cpp; do $CXX $FLAGS -c "$f" -o "$B/$(basename "$f" .cpp).o" & pids+=($!); done
for p in "${pids[@]}"; do wait "$p"; done
case "$(uname)" in Darwin) $CXX -shared -o "$B/warpline.so" "$B"/*.o -framework Accelerate -lpthread ;; *) $CXX -shared -o "$B/warpline.so" "$B"/*.o -lpthread -ldl ;; esac
ln -sfn "$(pwd)/Content" "$B/Content"

if [ ! -d build/tools/sample-plugin-sdk ]; then
  git clone --depth 1 https://github.com/keremimo/sample-plugin-sdk.git build/tools/sample-plugin-sdk
  git clone --depth 1 https://github.com/free-audio/clap.git build/tools/clap
  rmdir build/tools/sample-plugin-sdk/third_party/clap 2>/dev/null || true
  ln -sfn "$(pwd)/build/tools/clap" build/tools/sample-plugin-sdk/third_party/clap
fi
make -C build/tools/sample-plugin-sdk build/sample-preview >/dev/null

OUT=build/pocket-preview; rm -rf "$OUT"
export WARPLINE_POCKET_CHECK=1 WARPLINE_POCKET_NOANIM=1
build/tools/sample-plugin-sdk/build/sample-preview "$B/warpline.so" "$OUT" \
  push wheel:6 push minus wheel:2 push push push push minus push wheel:1 minus minus minus \
  wheel:1 push push wheel:2 push minus minus minus wheel:3 push push wheel:2 push minus minus minus \
  shift wheel:1 shift
echo "PNG steps are in $OUT"
