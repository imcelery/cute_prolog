param(
    [string] $Swi = "$PSScriptRoot/../.tools/swi/bin/swipl.exe",
    [string] $GnuCompiler = "$PSScriptRoot/../.tools/gnu/bin/gplc.exe"
)

$ErrorActionPreference = 'Stop'
$Swi = (Resolve-Path -LiteralPath $Swi).Path
$GnuCompiler = (Resolve-Path -LiteralPath $GnuCompiler).Path
$previousPath = $env:PATH
$previousGlobalSize = $env:GLOBALSZ
$env:PATH = (Split-Path -Parent $GnuCompiler) + ';' + $previousPath
$output = Join-Path $PSScriptRoot 'out'
New-Item -ItemType Directory -Force $output | Out-Null

Push-Location $PSScriptRoot
try {
    & {
        for ($i = 1; $i -le 1024; $i++) {
            'first_key({0},{1}).' -f $i, ($i % 31)
        }
        for ($i = 1; $i -le 1024; $i++) {
            'second_key({0},{1}).' -f ($i % 31), $i
        }
    } | Set-Content out/facts.pl -Encoding ascii
    ':- initialization((main(real_time) -> halt ; halt(1))).' |
        Set-Content out/entry.pl -Encoding ascii

    & $Swi --version
    & $GnuCompiler --version
    $env:GLOBALSZ = '524288'
    & $GnuCompiler --no-top-level -o out/gnu-native.exe bench.pl out/entry.pl
    if ($LASTEXITCODE -ne 0) { throw 'GNU Prolog compilation failed' }
    & cl.exe /nologo /std:c++20 /O2 /EHsc /W4 /WX /Foout/ /Feout/cpp-bench.exe bench.cpp fact_table.cpp
    if ($LASTEXITCODE -ne 0) { throw 'C++ compilation failed' }

    $expected = @{
        index_first = '7493087'
        index_second = '749240'
        index_missing = '0'
        arithmetic = '13704'
        unify = '35000000'
        unify_control = '35000000'
        backtrack = 'done'
    }

    $iterations = @{
        index_first = '500000'
        index_second = '50000'
        index_missing = '500000'
        arithmetic = '5000000'
        unify = '5000000'
        unify_control = '5000000'
        backtrack = '5000000'
    }

    $allRows = foreach ($engine in 'SWI', 'GNU native', 'C++ indexed', 'C++ scan') {
        switch ($engine) {
            'SWI' { $lines = & $Swi -q -f none -O -s bench.pl -g 'main(walltime),halt' -t 'halt(1)' }
            'GNU native' { $lines = & ./out/gnu-native.exe }
            'C++ indexed' { $lines = & ./out/cpp-bench.exe out/facts.pl indexed }
            'C++ scan' { $lines = & ./out/cpp-bench.exe out/facts.pl scan }
        }
        if ($LASTEXITCODE -ne 0) { throw "$engine benchmark failed" }
        $rows = @($lines | Where-Object { $_ -like 'result,*' } |
            ConvertFrom-Csv -Header marker, work, sample, iterations, ms, check)
        $workloads = if ($engine -eq 'C++ scan') {
            @('index_first', 'index_second', 'index_missing')
        } else {
            $expected.Keys
        }
        if ($rows.Count -ne 7 * @($workloads).Count) { throw "$engine returned an unexpected sample count" }
        foreach ($name in $workloads) {
            $samples = @($rows | Where-Object work -eq $name)
            if (($samples.sample -join ',') -ne '1,2,3,4,5,6,7' -or
                ($samples.check -ne $expected[$name]).Count -gt 0 -or
                ($samples.iterations -ne $iterations[$name]).Count -gt 0) {
                throw "$engine returned unexpected data for $name"
            }
        }
        $rows | Select-Object @{n='engine'; e={$engine}}, work, sample, iterations, ms, check
    }
    $allRows | Export-Csv out/results.csv -NoTypeInformation
    $allRows | Where-Object sample -ne '1' | Group-Object engine,work | ForEach-Object {
        $sample = $_.Group[0]
        $times = @($_.Group.ms | ForEach-Object { [double]$_ } | Sort-Object)
        $median = ($times[2] + $times[3]) / 2
        [pscustomobject]@{
            Engine = $sample.engine
            Work = $sample.work
            Iterations = $sample.iterations
            MedianMs = $median
            MinMs = $times[0]
            MaxMs = $times[-1]
            NsPerIteration = [math]::Round($median * 1000000 / [int]$sample.iterations, 1)
        }
    } | Tee-Object -Variable summary | Format-Table -AutoSize
    $summary | Export-Csv out/summary.csv -NoTypeInformation
} finally {
    Pop-Location
    $env:PATH = $previousPath
    $env:GLOBALSZ = $previousGlobalSize
}
