param(
    [string] $Swi = "$PSScriptRoot/../.tools/swi/bin/swipl.exe",
    [string] $GnuCompiler = "$PSScriptRoot/../.tools/gnu/bin/gplc.exe"
)

$ErrorActionPreference = 'Stop'
$Swi = (Resolve-Path -LiteralPath $Swi).Path
$GnuCompiler = (Resolve-Path -LiteralPath $GnuCompiler).Path
$report = New-Item -ItemType Directory -Force "$PSScriptRoot/out/compatibility"
$previous = $env:CUTE_COMPAT_OUT
$env:CUTE_COMPAT_OUT = Join-Path $report.FullName 'answers.jsonl'
Set-Content -LiteralPath $env:CUTE_COMPAT_OUT -Value '' -Encoding utf8

try {
    $probe = Join-Path $report.Parent.FullName 'gnu-probe.pl'
    $probeExe = Join-Path $report.Parent.FullName 'gnu-probe.exe'
    ':- initialization(halt).' | Set-Content -LiteralPath $probe -Encoding ascii
    $path = $env:PATH
    $globalSize = $env:GLOBALSZ
    try {
        $env:PATH = (Split-Path -Parent $GnuCompiler) + ';' + $path
        $env:GLOBALSZ = '524288'
        & $GnuCompiler --verbose --no-demangling --no-top-level -o $probeExe $probe
        if ($LASTEXITCODE -ne 0) { throw 'GNU Prolog could not build the compiler smoke test' }
        & $probeExe
        if ($LASTEXITCODE -ne 0) { throw 'The GNU compiler smoke test did not run' }
    } finally {
        $env:PATH = $path
        $env:GLOBALSZ = $globalSize
    }
    $errors = [Collections.Generic.List[string]]::new()
    $suites = [ordered]@{
        core = { & "$PSScriptRoot/ci.ps1" }
        surface = { & "$PSScriptRoot/run-native-surface.ps1" -Swi $Swi -GnuCompiler $GnuCompiler }
        features = { & "$PSScriptRoot/run-native-features.ps1" -Swi $Swi -GnuCompiler $GnuCompiler }
        recursion = { & "$PSScriptRoot/run-recursive.ps1" -Native -Swi $Swi -GnuCompiler $GnuCompiler }
        extensions = {
            & "$PSScriptRoot/run-iso-extensions.ps1" -Swi $Swi -Compiled "$PSScriptRoot/out/ci-compiled.exe"
        }
    }
    foreach ($suite in $suites.Keys) {
        Write-Host "Running $suite"
        try {
            if ($suite -eq 'core') { $destination = $env:CUTE_COMPAT_OUT; $env:CUTE_COMPAT_OUT = '' }
            & $suites[$suite] *> (Join-Path $report.FullName "$suite.log")
        } catch {
            $errors.Add("$suite failed: $($_.Exception.Message)")
            Get-Content -LiteralPath (Join-Path $report.FullName "$suite.log") -Tail 15 | Write-Host
        } finally {
            if ($suite -eq 'core') { $env:CUTE_COMPAT_OUT = $destination }
        }
    }
    $observed = @(Get-Content -LiteralPath $env:CUTE_COMPAT_OUT |
        Where-Object { $_ } | ForEach-Object { $_ | ConvertFrom-Json })
    $rows = foreach ($group in ($observed | Group-Object Suite,Case)) {
        $cute = $group.Group | Where-Object Engine -eq CUTE | Select-Object -First 1
        $values = @{}
        $comparison = @{}
        foreach ($engine in 'SWI','GNU') {
            $row = $group.Group | Where-Object Engine -eq $engine | Select-Object -First 1
            $values[$engine] = $row.Observed
            $comparison[$engine] = if (!$row -or !$cute) { 'not run' }
                elseif ($row.Observed -cne $row.Expected -or $cute.Observed -cne $cute.Expected) { 'regression' }
                elseif ($row.Observed -ceq $cute.Observed) { 'match' }
                else { 'known difference' }
        }
        $first = $group.Group[0]
        [pscustomobject]@{
            Suite = $first.Suite; Case = $first.Case; CUTE = $cute.Observed
            SWI = $values.SWI; GNU = $values.GNU
            VersusSWI = $comparison.SWI; VersusGNU = $comparison.GNU
        }
    }
    $rows | Export-Csv (Join-Path $report.FullName 'comparison.csv') -NoTypeInformation -Encoding utf8
    $swiVersion = (& $Swi --version | Select-Object -First 1)
    $gnuVersion = [string](& $GnuCompiler --version 2>&1 | Select-Object -First 1)
    $md = @('# Compatibility report', '', "- $swiVersion", "- $gnuVersion", '',
        '| Reference | Match | Known difference | Regression | Not run |', '|---|---:|---:|---:|---:|')
    foreach ($engine in 'SWI','GNU') {
        $counts = @('match','known difference','regression','not run' | ForEach-Object {
            $verdict = $_
            @($rows | Where-Object { $_."Versus$engine" -eq $verdict }).Count
        })
        $md += "| $engine | $($counts -join ' | ') |"
    }
    $md += '', 'Each ordered answer sequence and exit-status check is recorded in comparison.csv.'
    $diff = @($rows | Where-Object { $_.VersusSWI -eq 'known difference' -or $_.VersusGNU -eq 'known difference' })
    if ($diff.Count) {
        $md += '', '| Suite | Case | CUTE | SWI | GNU |', '|---|---|---|---|---|'
        foreach ($row in $diff) { $md += "| $($row.Suite) | $($row.Case) | $($row.CUTE) | $($row.SWI) | $($row.GNU) |" }
    }
    if ($errors.Count) { $md += '', '## Suite failures', ''; $md += $errors | ForEach-Object { "- $_" } }
    $md | Set-Content (Join-Path $report.FullName 'summary.md') -Encoding utf8
    if ($env:GITHUB_STEP_SUMMARY) { Add-Content -LiteralPath $env:GITHUB_STEP_SUMMARY -Value $md }
    $md | Write-Output
    if ($errors.Count -or @($observed | Where-Object { $_.Observed -cne $_.Expected }).Count) {
        throw 'Compatibility checks failed. See the report and suite logs.'
    }
} finally {
    $env:CUTE_COMPAT_OUT = $previous
}
