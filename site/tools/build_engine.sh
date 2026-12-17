#!/usr/bin/env bash
# Compiles the matched-comparison engine (replay and its shared statistical code)
# to WebAssembly for the site: site/engine/rcaviar.{js,wasm,data}.
# Needs Emscripten (emsdk) activated in this shell:  source <emsdk>/emsdk_env.sh
set -euo pipefail
repo="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)"
cd "$repo"
command -v em++ >/dev/null || { echo "em++ not found: activate emsdk first (source <emsdk>/emsdk_env.sh)"; exit 1; }
emcmake cmake -S . -B build/wasm -DCMAKE_BUILD_TYPE=Release
cmake --build build/wasm --target web_engine --parallel
