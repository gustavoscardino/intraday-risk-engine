#!/usr/bin/env bash
# Compiles the matched-comparison engine (single_stock and its shared statistical code)
# to WebAssembly for the dashboard: dashboard/engine/rcaviar.{js,wasm,data}.
# Needs Emscripten (emsdk) activated in this shell:  source <emsdk>/emsdk_env.sh
set -euo pipefail
repo="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)"
cd "$repo"
command -v em++ >/dev/null || { echo "em++ not found: activate emsdk first (source <emsdk>/emsdk_env.sh)"; exit 1; }
mkdir -p dashboard/engine
em++ -O3 -std=c++20 -fwasm-exceptions -Wall -Wextra \
  -I common/include -I single_stock/source/include -I common/garch_t/include -I common/ewma/include \
  single_stock/source/wasm/engine_api.cpp \
  single_stock/source/src/model.cpp \
  single_stock/source/src/shared_data.cpp single_stock/source/src/replay.cpp \
  common/garch_t/src/math.cpp common/garch_t/src/optimize.cpp common/garch_t/src/garch.cpp \
  common/garch_t/src/risk.cpp common/garch_t/src/backtest.cpp common/garch_t/src/market_data.cpp \
  common/garch_t/src/data_quality.cpp common/src/jump_filter.cpp \
  common/ewma/src/math.cpp common/ewma/src/ewma.cpp common/ewma/src/seasonality.cpp \
  -lembind -sMODULARIZE=1 -sEXPORT_ES6=1 -sEXPORT_NAME=createEngine -sENVIRONMENT=web,worker \
  -sALLOW_MEMORY_GROWTH=1 -sFILESYSTEM=1 \
  --preload-file data/synthetic/assets.csv@/data/synthetic/assets.csv \
  --preload-file data/synthetic/prices_15m.csv@/data/synthetic/prices_15m.csv \
  --preload-file data/b3_real/assets.csv@/data/b3_real/assets.csv \
  --preload-file data/b3_real/prices_15m.csv@/data/b3_real/prices_15m.csv \
  -o dashboard/engine/rcaviar.js
echo "built dashboard/engine/rcaviar.{js,wasm,data}"
