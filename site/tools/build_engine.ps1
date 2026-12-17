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
& emcmake cmake -S . -B build/wasm -DCMAKE_BUILD_TYPE=Release
if ($LASTEXITCODE) { throw "WebAssembly configuration failed" }
& cmake --build build/wasm --config Release --target web_engine --parallel
if ($LASTEXITCODE) { throw "WebAssembly build failed" }
