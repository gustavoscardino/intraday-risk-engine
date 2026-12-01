# Compiles the matched-comparison engine (replay and its shared statistical code)
# to WebAssembly for the site: site\engine\rcaviar.{js,wasm,data}.
# Needs Emscripten (emsdk). Usage, from any folder:
#   powershell -ExecutionPolicy Bypass -File site\tools\build_engine.ps1 [-Emsdk C:\path\to\emsdk]
param([string]$Emsdk = "$env:USERPROFILE\emsdk")
$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path "$PSScriptRoot\..\..").Path
if (-not (Get-Command em++ -ErrorAction SilentlyContinue)) {
    if (-not (Test-Path "$Emsdk\emsdk_env.ps1")) { throw "em++ not found and no emsdk at $Emsdk (pass -Emsdk)" }
    . "$Emsdk\emsdk_env.ps1" | Out-Null
}
Set-Location $repo
New-Item -ItemType Directory -Force site\engine | Out-Null
$sources = @(
    'replay/wasm/engine_api.cpp',
    'replay/src/model.cpp',
    'replay/src/shared_data.cpp', 'replay/src/replay.cpp',
    'common/garch_t/src/math.cpp', 'common/garch_t/src/optimize.cpp', 'common/garch_t/src/garch.cpp',
    'common/garch_t/src/risk.cpp', 'common/garch_t/src/backtest.cpp', 'common/garch_t/src/market_data.cpp',
    'common/garch_t/src/data_quality.cpp', 'common/src/jump_filter.cpp',
    'common/ewma/src/math.cpp', 'common/ewma/src/ewma.cpp', 'common/ewma/src/seasonality.cpp')
$data = @('synthetic/assets.csv', 'synthetic/prices_15m.csv', 'b3_real/assets.csv', 'b3_real/prices_15m.csv') |
    ForEach-Object { '--preload-file'; "data/$_@/data/$_" }
& em++ -O3 -std=c++20 -fwasm-exceptions -Wall -Wextra `
    -I common/include -I replay/include -I common/garch_t/include -I common/ewma/include `
    @sources -lembind -sMODULARIZE=1 -sEXPORT_ES6=1 -sEXPORT_NAME=createEngine '-sENVIRONMENT=web,worker' `
    -sALLOW_MEMORY_GROWTH=1 -sFILESYSTEM=1 @data -o site/engine/rcaviar.js
if ($LASTEXITCODE) { throw "em++ failed" }
Write-Host "built site\engine\rcaviar.{js,wasm,data}"
