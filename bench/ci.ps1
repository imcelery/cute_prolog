param([ValidateRange(1, 10000)] [int] $MedianBudgetMs = 250)

$ErrorActionPreference = 'Stop'
Push-Location $PSScriptRoot
try {
    & ./build-prolog.ps1
    Copy-Item out/prolog.exe out/cutepl.exe -Force

    $smoke = & ./out/cutepl.exe --query 'X is 40+2.'
    if ($LASTEXITCODE -ne 0 -or ($smoke -join "`n") -ne 'X = 42.') {
        throw 'Standalone arithmetic check failed'
    }

    & ./build-prolog.ps1 -Source @('native-surface.pl','native-ops-client.pl','native-unicode-fixture.pl','native-cycle.pl')
    Move-Item out/prolog.exe out/ci-compiled.exe -Force
    Copy-Item out/cutepl.exe out/prolog.exe -Force
    & ./run-iso-extensions.ps1 -NativeOnly -Native out/cutepl.exe -Compiled out/ci-compiled.exe

    $cycle = & ./out/ci-compiled.exe cycle_case check
    if ($LASTEXITCODE -ne 0 -or ($cycle -join ',') -ne '1,3') {
        throw 'Compiled cyclic unification check failed'
    }

    $counts = [ordered]@{ lists = 8000; grammar = 12000; collection = 12000; iso_sets = 6000 }
    $expected = @{ lists = '111,111'; grammar = '136'; collection = '18'; iso_sets = '348' }
    $benchArgs = @('--bench', 'surface_case') + @(foreach ($work in $counts.Keys) { $work; [string]$counts[$work] })
    $output = @(& ./out/ci-compiled.exe @benchArgs)
    if ($LASTEXITCODE -ne 0) { throw 'CI benchmarks failed' }
    $output | Set-Content out/ci-benchmark.txt -Encoding utf8
    $rows = @($output | Where-Object { $_ -like 'result,*' } |
        ConvertFrom-Csv -Header marker, work, sample, queries, ms, checksum)

    $summary = @('# CUTE Prolog benchmark', '', '| Workload | Median (ms) |', '|---|---:|')
    foreach ($work in $counts.Keys) {
        if ($output -notcontains "answers,$work,$($expected[$work])") { throw "Wrong answers for $work" }
        $check = 0
        foreach ($i in 1..$counts[$work]) {
            foreach ($answer in ($expected[$work] -split ',')) {
                $check = ($check * 33 + [int]$answer + 1) % 1000003
            }
        }
        $measurements = @($rows | Where-Object work -eq $work)
        $sampleIds = @($measurements.sample | Sort-Object -Unique)
        if (($sampleIds -join ',') -ne '1,2,3,4,5,6,7' -or $measurements.Count -ne 7 -or
            @($measurements | Where-Object { [int]$_.queries -ne $counts[$work] -or [int]$_.checksum -ne $check }).Count) {
            throw "Wrong samples or checksum for $work"
        }
        $ms = @($measurements | Where-Object sample -ne '1' |
            ForEach-Object { [double]::Parse($_.ms, [CultureInfo]::InvariantCulture) } | Sort-Object)
        $median = ($ms[2] + $ms[3]) / 2
        $summary += '| {0} | {1:F2} |' -f $work, $median
        if ($median -gt $MedianBudgetMs) { throw "$work exceeded the $MedianBudgetMs ms CI budget ($median ms)" }
    }
    $summary | Write-Output
    if ($env:GITHUB_STEP_SUMMARY) { Add-Content -LiteralPath $env:GITHUB_STEP_SUMMARY -Value $summary }
} finally {
    Pop-Location
}
