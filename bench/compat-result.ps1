function Write-CompatibilityResult {
    param($Suite, $Case, $Engine, $Observed, $Expected)
    if (!$env:CUTE_COMPAT_OUT) { return }
    $engineName = switch ($Engine) {
        'C++ native' { 'CUTE' }
        'GNU native' { 'GNU' }
        default { $Engine }
    }
    [pscustomobject]@{
        Suite = $Suite; Case = $Case; Engine = $engineName
        Observed = [string]$Observed; Expected = [string]$Expected
    } | ConvertTo-Json -Compress | Add-Content -LiteralPath $env:CUTE_COMPAT_OUT -Encoding utf8
}

function Get-CompatibilityAnswers {
    param([string[]] $Lines, [string] $Prefix)
    $matches = @($Lines | Where-Object { $_ -ceq $Prefix -or $_.StartsWith("$Prefix,") })
    if ($matches.Count -ne 1) { return "<missing or repeated output>" }
    if ($matches[0].Length -eq $Prefix.Length) { return '' }
    $matches[0].Substring($Prefix.Length + 1)
}
