param([string[]] $Source = @())

$ErrorActionPreference = 'Stop'
$inputs = @($Source | ForEach-Object { (Resolve-Path -LiteralPath $_).Path })

Push-Location $PSScriptRoot
try {
    New-Item -ItemType Directory -Force out/standalone | Out-Null
    & cl.exe /nologo /std:c++20 /utf-8 /O2 /EHsc /W4 /WX /Foout/standalone/ `
        /Feout/standalone/native-codegen.exe native_codegen.cpp logic.cpp
    if ($LASTEXITCODE -ne 0) { throw 'Code generator build failed' }
    & ./out/standalone/native-codegen.exe out/standalone/program.cpp @inputs
    if ($LASTEXITCODE -ne 0) { throw 'Prolog source generation failed' }
    & cl.exe /nologo /std:c++20 /utf-8 /O2 /Ob3 /GL /EHsc /W4 /WX /I. /DPROLOG_STANDALONE `
        /Foout/standalone/ /Feout/prolog.exe native_bench.cpp native_runtime.cpp native_terms.cpp `
        native_atoms.cpp native_io.cpp out/standalone/program.cpp /link /LTCG
    if ($LASTEXITCODE -ne 0) { throw 'Prolog executable build failed' }
    Get-Item -LiteralPath out/prolog.exe
} finally {
    Pop-Location
}
