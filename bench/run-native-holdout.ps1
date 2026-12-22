param(
    [string] $Swi = "$PSScriptRoot/../.tools/swi/bin/swipl.exe",
    [string] $GnuCompiler = "$PSScriptRoot/../.tools/gnu/bin/gplc.exe"
)

$ErrorActionPreference = 'Stop'
. "$PSScriptRoot/compat-result.ps1"
$Swi = (Resolve-Path -LiteralPath $Swi).Path
$GnuCompiler = (Resolve-Path -LiteralPath $GnuCompiler).Path
$previousPath = $env:PATH
Push-Location $PSScriptRoot
try {
    $env:PATH = (Split-Path -Parent $GnuCompiler) + ';' + $previousPath
    & ./out/native-codegen.exe out/native-holdout.cpp native-holdout.pl native-cycle.pl
    if ($LASTEXITCODE -ne 0) { throw 'Holdout generation failed' }
    & cl.exe /nologo /std:c++20 /utf-8 /O2 /Ob3 /GL /EHsc /W4 /WX /I. /Foout/ /Feout/native-holdout.exe native_bench.cpp native_runtime.cpp native_terms.cpp native_atoms.cpp native_io.cpp out/native-holdout.cpp /link /LTCG
    if ($LASTEXITCODE -ne 0) { throw 'Holdout native build failed' }
    ':- initialization((holdout_main -> halt ; halt(1))).' |
        Set-Content out/native-holdout-entry.pl -Encoding ascii
    & $GnuCompiler --no-top-level -o out/native-holdout-gnu.exe native-holdout-driver.pl out/native-holdout-entry.pl
    if ($LASTEXITCODE -ne 0) { throw 'Holdout GNU Prolog build failed' }

    $expected = [ordered]@{
        walk = @(2, 3, 4, 4, 5, 6)
        splits = @(-3, 2, 9, 2, 7)
        first = @(7)
        shared = @(-9)
        rollback = @(2, 2)
        empty = @()
        if_rewind = @(7)
        if_commit = @()
        exception_past_cut = @(12)
        exception_condition = @(13)
    }
    $swiAnswers = & $Swi -q -f none -O -s native-holdout-driver.pl -g 'holdout_main,halt' -t 'halt(1)'
    if ($LASTEXITCODE -ne 0) { throw 'Holdout SWI query failed' }
    $gnuAnswers = & ./out/native-holdout-gnu.exe
    if ($LASTEXITCODE -ne 0) { throw 'Holdout GNU query failed' }
    $report = foreach ($case in $expected.Keys) {
        $cpp = @(& ./out/native-holdout.exe example $case)
        if ($LASTEXITCODE -ne 0) { throw "Holdout native query failed: $case" }
        $expectedText = $expected[$case] -join ','
        Write-CompatibilityResult holdout $case CUTE ($cpp -join ',') $expectedText
        Write-CompatibilityResult holdout $case SWI (Get-CompatibilityAnswers $swiAnswers $case) $expectedText
        Write-CompatibilityResult holdout $case GNU (Get-CompatibilityAnswers $gnuAnswers $case) $expectedText
        $line = if ($expectedText) { "$case,$expectedText" } else { $case }
        if (($cpp -join ',') -ne $expectedText -or $swiAnswers -notcontains $line -or
            $gnuAnswers -notcontains $line) {
            throw "Holdout ordered answers differ for $case"
        }
        [pscustomobject]@{ Case = $case; Answers = $expectedText }
    }
    if ($swiAnswers.Count -ne $expected.Count -or $gnuAnswers.Count -ne $expected.Count) {
        throw 'Holdout Prolog output has unexpected rows'
    }
    $cycle = @(& ./out/native-holdout.exe cycle_case check)
    Write-CompatibilityResult holdout cyclic_unification CUTE ($cycle -join ',') '1,3'
    if ($LASTEXITCODE -ne 0 -or ($cycle -join ',') -ne '1,3') {
        throw 'Holdout native rational-tree unification failed'
    }
    $report | Export-Csv out/native-holdout-results.csv -NoTypeInformation
    $report | Format-Table -AutoSize
} finally {
    $env:PATH = $previousPath
    Pop-Location
}
