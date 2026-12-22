param(
    [string] $Swi = "$PSScriptRoot/../.tools/swi/bin/swipl.exe",
    [string] $GnuCompiler = "$PSScriptRoot/../.tools/gnu/bin/gplc.exe",
    [switch] $GeneralOnly,
    [switch] $RequireWin,
    [switch] $Native,
    [ValidateRange(1, 128)] [int] $ListSize = 96,
    [ValidateRange(-1, 62)] [int] $LogicalCpu = -1
)

$ErrorActionPreference = 'Stop'
. "$PSScriptRoot/compat-result.ps1"
if ($RequireWin -or $Native) { $GeneralOnly = $true }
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
    $inputValues = @(1..$ListSize | ForEach-Object { 1 + (($_ * 7) % 23) })
    $incoming = @{}
    & {
        foreach ($i in 1..768) {
            'edge({0},{1}).' -f (2000 + $i), (3000 + $i)
        }
        $previous = @(1)
        foreach ($layer in 1..7) {
            $next = if ($layer -eq 7) { @(999) } else { @((10 * $layer), (10 * $layer + 1)) }
            foreach ($target in $next) {
                $incoming[$target] = $previous
                foreach ($source in $previous) {
                    'edge({0},{1}).' -f $source, $target
                }
            }
            $previous = @($next)
        }
        $term = 'nil'
        for ($i = $inputValues.Count - 1; $i -ge 0; --$i) {
            $term = 'cell({0},{1})' -f $inputValues[$i], $term
        }
        "input($term)."
        "unify_left($term)."
        "unify_right($term)."
    } | Set-Content out/recursive-data.pl -Encoding ascii

    function Get-Ancestors([int] $target) {
        $parents = $incoming[$target]
        if ($null -ne $parents) {
            $parents
            foreach ($parentId in $parents) { Get-Ancestors $parentId }
        }
    }

    $expected = @{
        graph = @(Get-Ancestors 999)
        reverse = @($inputValues[-1])
        pick = @($inputValues | Where-Object { $_ -in 3, 7, 11 })
        reverse_full = @(for ($i = $inputValues.Count - 1; $i -ge 0; --$i) { $inputValues[$i] })
    }
    $iterations = @{ graph = 120; reverse = 2000; pick = 1500; reverse_full = 2000 }
    if ($GeneralOnly) {
        $expected.unify = @(17)
        $expected.rollback = @($inputValues | Where-Object { $_ -eq 7 })
        $expected.join = @(
            foreach ($middle in $incoming[999]) {
                foreach ($node in $incoming[$middle]) {
                    foreach ($parentId in $incoming[$node]) { $node }
                }
            }
        )
        $iterations.unify = 3000
        $iterations.rollback = 1500
        $iterations.join = 500
    }
    $checks = @{}
    foreach ($name in $iterations.Keys) {
        $check = 0
        for ($i = 0; $i -lt $iterations[$name]; ++$i) {
            foreach ($value in $expected[$name]) {
                $check = ($check * 33 + $value + 1) % 1000003
            }
        }
        $checks[$name] = [string]$check
    }

    $suite = if ($GeneralOnly) { 'general' } else { 'standard' }
    ":- initialization((recursive_main(real_time,$suite) -> halt ; halt(1)))." |
        Set-Content out/recursive-entry.pl -Encoding ascii
    & $Swi --version
    & $GnuCompiler --version
    & $GnuCompiler --no-top-level -o out/recursive-gnu.exe recursive-bench.pl out/recursive-entry.pl
    if ($LASTEXITCODE -ne 0) { throw 'GNU Prolog compilation failed' }
    & cl.exe /nologo /std:c++20 /O2 /EHsc /W4 /WX /Foout/ /Feout/recursive-cpp.exe recursive-bench.cpp logic.cpp compiled_queries.cpp
    if ($LASTEXITCODE -ne 0) { throw 'C++ compilation failed' }
    if ($Native) {
        & cl.exe /nologo /std:c++20 /O2 /EHsc /W4 /WX /Foout/ /Feout/native-codegen.exe native_codegen.cpp logic.cpp
        if ($LASTEXITCODE -ne 0) { throw 'C++ code generator build failed' }
        & ./out/native-codegen.exe out/native-program.cpp recursive-rules.pl out/recursive-data.pl general-rules.pl
        if ($LASTEXITCODE -ne 0) { throw 'C++ generation failed' }
        & cl.exe /nologo /std:c++20 /utf-8 /O2 /Ob3 /GL /EHsc /W4 /WX /I. /Foout/ /Feout/native-prolog.exe native_bench.cpp native_runtime.cpp native_terms.cpp native_atoms.cpp native_io.cpp out/native-program.cpp /link /LTCG
        if ($LASTEXITCODE -ne 0) { throw 'Native Prolog build failed' }
    }

    $engines = if ($GeneralOnly) { @('SWI', 'GNU native', 'C++ general') } else {
        @('SWI', 'GNU native', 'C++ compiled', 'C++ indexed', 'C++ scan')
    }
    if ($Native) { $engines += 'C++ native' }
    $prefix = if ($Native) { 'native' } elseif ($GeneralOnly) { 'general' } else { 'recursive' }
    if ($ListSize -ne 96) { $prefix += "-list$ListSize" }
    $allRows = foreach ($engine in $engines) {
        Write-Host "Running $engine"
        switch ($engine) {
            'SWI' {
                $lines = & $Swi -q -f none -O -s recursive-bench.pl -g "recursive_main(walltime,$suite),halt" -t 'halt(1)'
            }
            'GNU native' { $lines = & ./out/recursive-gnu.exe }
            'C++ compiled' {
                $lines = & ./out/recursive-cpp.exe recursive-rules.pl out/recursive-data.pl compiled
            }
            'C++ indexed' { $lines = & ./out/recursive-cpp.exe recursive-rules.pl out/recursive-data.pl indexed }
            'C++ scan' { $lines = & ./out/recursive-cpp.exe recursive-rules.pl out/recursive-data.pl scan }
            'C++ general' { $lines = & ./out/recursive-cpp.exe recursive-rules.pl out/recursive-data.pl general }
            'C++ native' { $lines = & ./out/native-prolog.exe }
        }
        if ($LASTEXITCODE -ne 0) { throw "$engine benchmark failed" }
        if ($engine -eq 'C++ compiled' -and $lines -notcontains 'plan,compiled') {
            throw 'C++ did not compile the recursive workload'
        }
        $lines | Set-Content "out/$prefix-$($engine.Replace(' ', '-')).txt" -Encoding ascii
        $rows = @($lines | Where-Object { $_ -like 'result,*' } |
            ConvertFrom-Csv -Header marker, work, sample, iterations, ms, check)
        if ($rows.Count -ne 7 * $iterations.Count) { throw "$engine returned an unexpected sample count" }
        foreach ($name in $iterations.Keys) {
            if ($engine -in 'SWI','GNU native','C++ native') {
                Write-CompatibilityResult recursive $name $engine (Get-CompatibilityAnswers $lines "answers,$name") ($expected[$name] -join ',')
            }
            $answers = @($lines | Where-Object { $_ -eq "answers,$name" -or $_ -like "answers,$name,*" })
            $answerLine = "answers,$name"
            if ($expected[$name].Count) { $answerLine += ",$($expected[$name] -join ',')" }
            if ($answers.Count -ne 1 -or $answers[0] -ne $answerLine) {
                throw "$engine returned unexpected ordered answers for $name"
            }
            $samples = @($rows | Where-Object work -eq $name)
            if (($samples.sample -join ',') -ne '1,2,3,4,5,6,7' -or
                ($samples.check -ne $checks[$name]).Count -gt 0 -or
                ($samples.iterations -ne [string]$iterations[$name]).Count -gt 0) {
                throw "$engine returned unexpected measurements for $name"
            }
        }
        $rows | Select-Object @{n='engine'; e={$engine}}, work, sample, iterations, ms, check
    }
    $allRows | Export-Csv "out/$prefix-results.csv" -NoTypeInformation
    $allRows | Where-Object sample -ne '1' | Group-Object engine,work | ForEach-Object {
        $sample = $_.Group[0]
        $times = @($_.Group.ms | ForEach-Object { [double]$_ } | Sort-Object)
        [pscustomobject]@{
            Engine = $sample.engine
            Work = $sample.work
            Queries = $sample.iterations
            Answers = $expected[$sample.work].Count
            MedianMs = [math]::Round(($times[2] + $times[3]) / 2, 4)
            MinMs = $times[0]
            MaxMs = $times[-1]
        }
    } | Tee-Object -Variable summary | Format-Table -AutoSize
    $summary | Export-Csv "out/$prefix-summary.csv" -NoTypeInformation
    if ($Native) {
        & ./run-native-holdout.ps1 -Swi $Swi -GnuCompiler $GnuCompiler
    }
    if ($GeneralOnly) {
        $candidate = if ($Native) { 'C++ native' } else { 'C++ general' }
        $verdict = foreach ($name in ($iterations.Keys | Sort-Object)) {
            $measurements = @($summary | Where-Object Work -eq $name)
            $cpp = $measurements | Where-Object Engine -eq $candidate
            $best = $measurements | Where-Object { $_.Engine -in 'SWI', 'GNU native' } |
                Sort-Object MedianMs | Select-Object -First 1
            [pscustomobject]@{
                Work = $name
                CppMs = $cpp.MedianMs
                BestProlog = $best.Engine
                BestPrologMs = $best.MedianMs
                CppWins = $cpp.MedianMs -lt $best.MedianMs
            }
        }
        $verdict | Export-Csv "out/$prefix-verdict.csv" -NoTypeInformation
        $verdict | Format-Table -AutoSize
        $misses = @($verdict | Where-Object { !$_.CppWins })
        if ($RequireWin -and $misses.Count -gt 0) {
            throw "$candidate did not beat both Prologs on: $($misses.Work -join ', ')"
        }
    }
} finally {
    Pop-Location
    $env:PATH = $previousPath
    $env:GLOBALSZ = $previousGlobalSize
    if ($null -ne $previousAffinity) {
        $process.ProcessorAffinity = $previousAffinity
    }
}
