param(
    [string] $Swi = "$PSScriptRoot/../.tools/swi/bin/swipl.exe",
    [string] $GnuCompiler = "$PSScriptRoot/../.tools/gnu/bin/gplc.exe",
    [ValidateRange(-1, 62)] [int] $LogicalCpu = -1
)

$ErrorActionPreference = 'Stop'
. "$PSScriptRoot/compat-result.ps1"
$Swi = (Resolve-Path -LiteralPath $Swi).Path
$GnuCompiler = (Resolve-Path -LiteralPath $GnuCompiler).Path
$previousPath = $env:PATH
$previousGlobalSize = $env:GLOBALSZ
$process = Get-Process -Id $PID
$previousAffinity = $null

Push-Location $PSScriptRoot
try {
    if ($LogicalCpu -ge 0) {
        $mask = [long]1 -shl $LogicalCpu
        $allowed = $process.ProcessorAffinity
        if (($allowed.ToInt64() -band $mask) -eq 0) {
            throw "Logical CPU $LogicalCpu is outside the process affinity mask"
        }
        $process.ProcessorAffinity = [IntPtr]$mask
        $previousAffinity = $allowed
    }
    $env:PATH = (Split-Path -Parent $GnuCompiler) + ';' + $previousPath
    $env:GLOBALSZ = '524288'
    New-Item -ItemType Directory -Force out | Out-Null
    & cl.exe /nologo /std:c++20 /O2 /EHsc /W4 /WX /Foout/ /Feout/native-codegen.exe native_codegen.cpp logic.cpp
    if ($LASTEXITCODE -ne 0) { throw 'Code generator build failed' }
    & ./out/native-codegen.exe out/native-features.cpp native-features.pl
    if ($LASTEXITCODE -ne 0) { throw 'Native feature generation failed' }
    & cl.exe /nologo /std:c++20 /utf-8 /O2 /Ob3 /GL /EHsc /W4 /WX /I. /Foout/ /Feout/native-features.exe native_bench.cpp native_runtime.cpp native_terms.cpp native_atoms.cpp native_io.cpp out/native-features.cpp /link /LTCG
    if ($LASTEXITCODE -ne 0) { throw 'Native feature build failed' }

    ':- initialization((feature_main(real_time) -> halt ; halt(1))).' |
        Set-Content out/native-features-entry.pl -Encoding ascii
    & $GnuCompiler --no-top-level -o out/native-features-gnu.exe native-features-driver.pl out/native-features-entry.pl
    if ($LASTEXITCODE -ne 0) { throw 'GNU feature build failed' }

    $semantics = [ordered]@{
        signed = @(7)
        precedence = @(9)
        cut_failure = @()
        cut_nested = @(11, 21)
        cut_twice = @(351, 352)
        snapshot = @(1, 2)
        lifecycle = @(1, 2)
        retract_backtrack = @(1, 1, 2)
        nested = @(7)
        retractall_binding = @(9)
        initial_rule = @(2, 8, 8)
        fresh_fact = @(13)
        copied_rule = @(8, 11, 11)
        rule_cut = @(111, 112, 211, 212)
        retract_rule = @(99)
        rule_snapshot = @(1, 4, 4)
        rule_update = @(42)
        nested_fresh = @(7)
        rule_recursion = @(10)
        or_order = @(1, 2, 1)
        or_rewind = @(2)
        or_cut = @(1)
        or_cut_boundary = @()
        if_first = @(31, 32)
        if_no_else = @()
        if_else = @(8)
        if_cond_cut = @(1, 2)
        if_then_cut = @(1)
        meta_var = @(1, 2, 7)
        meta_cut = @(11, 21)
        meta_fail_cut = @(8)
        catcher_rewind = @(7)
        catcher_rethrow = @(7)
        catcher_recovery_throw = @(9)
        catcher_continuation = @(11)
        catcher_arithmetic = @(5, 5)
        catcher_instantiation = @(6)
        catcher_vars = @(4)
        catcher_shared_goal = @(7)
        rule_control = @(1)
    }
    $iterations = [ordered]@{
        arithmetic = 1000; cut = 20000; dynamic = 1000; runtime_rule = 2000; variable_fact = 2000; reused_rule = 20000
        disjunction = 12000; conditional = 16000; meta_call = 16000; exception = 10000
    }
    $expected = @{
        arithmetic = @(364); cut = @(31, 32); dynamic = @(73); runtime_rule = @(4, 7, 7); variable_fact = @(13); reused_rule = @(4, 7, 7)
        disjunction = @(1, 2, 1, 2, 3, 4, 5, 6); conditional = @(1, 2, 3, 14, 15, 16); meta_call = @(1, 2); exception = @(2)
    }
    $checks = @{}
    foreach ($case in $iterations.Keys) {
        $check = 0
        for ($i = 0; $i -lt $iterations[$case]; ++$i) {
            foreach ($value in $expected[$case]) {
                $check = ($check * 33 + $value + 1) % 1000003
            }
        }
        $checks[$case] = [string]$check
    }

    $allRows = foreach ($engine in 'SWI', 'GNU native', 'C++ native') {
        Write-Host "Running $engine"
        switch ($engine) {
            'SWI' {
                $lines = & $Swi -q -f none -O -s native-features-driver.pl -g 'feature_main(walltime),halt' -t 'halt(1)'
            }
            'GNU native' { $lines = & ./out/native-features-gnu.exe }
            'C++ native' {
                $arguments = foreach ($case in $iterations.Keys) { $case; [string]$iterations[$case] }
                $lines = & ./out/native-features.exe --bench feature_case @arguments
            }
        }
        if ($LASTEXITCODE -ne 0) { throw "$engine feature run failed" }
        $lines | Set-Content "out/features-$($engine.Replace(' ', '-')).txt" -Encoding ascii
        foreach ($case in $semantics.Keys) {
            $values = if ($case -eq 'catcher_shared_goal' -and $engine -eq 'SWI') {
                '107'
            } else {
                $semantics[$case] -join ','
            }
            if ($engine -eq 'C++ native') {
                $actual = @(& ./out/native-features.exe feature_check $case)
                $status = $LASTEXITCODE
                Write-CompatibilityResult features $case $engine ($actual -join ',') $values
                if ($status -ne 0 -or ($actual -join ',') -ne $values) {
                    throw "$engine does not match expected semantics of $case"
                }
            } else {
                $line = if ($values) { "$case,$values" } else { $case }
                Write-CompatibilityResult features $case $engine (Get-CompatibilityAnswers $lines $case) $values
                if ($lines -notcontains $line) { throw "$engine does not match expected semantics of $case" }
            }
        }

        $rows = @($lines | Where-Object { $_ -like 'result,*' } |
            ConvertFrom-Csv -Header marker, work, sample, iterations, ms, check)
        if ($rows.Count -ne 7 * $iterations.Count) { throw "$engine returned an unexpected sample count" }
        foreach ($case in $iterations.Keys) {
            Write-CompatibilityResult features-workload $case $engine (Get-CompatibilityAnswers $lines "answers,$case") ($expected[$case] -join ',')
            if ($lines -notcontains "answers,$case,$($expected[$case] -join ',')") {
                throw "$engine returned unexpected workload answers for $case"
            }
            $samples = @($rows | Where-Object work -eq $case)
            if (($samples.sample -join ',') -ne '1,2,3,4,5,6,7' -or
                ($samples.check -ne $checks[$case]).Count -gt 0 -or
                ($samples.iterations -ne [string]$iterations[$case]).Count -gt 0) {
                throw "$engine returned unexpected measurements for $case"
            }
        }
        $rows | Select-Object @{n='engine'; e={$engine}}, work, sample, iterations, ms, check
    }
    $allRows | Export-Csv out/features-results.csv -NoTypeInformation
    $summary = $allRows | Where-Object sample -ne '1' | Group-Object engine,work | ForEach-Object {
        $sample = $_.Group[0]
        $times = @($_.Group.ms | ForEach-Object { [double]$_ } | Sort-Object)
        [pscustomobject]@{
            Engine = $sample.engine
            Work = $sample.work
            Queries = $sample.iterations
            MedianMs = [math]::Round(($times[2] + $times[3]) / 2, 4)
            MinMs = $times[0]
            MaxMs = $times[-1]
        }
    }
    $summary | Export-Csv out/features-summary.csv -NoTypeInformation
    $summary | Format-Table -AutoSize
} finally {
    Pop-Location
    $env:PATH = $previousPath
    $env:GLOBALSZ = $previousGlobalSize
    if ($null -ne $previousAffinity) {
        $process.ProcessorAffinity = $previousAffinity
    }
}
