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

function Invoke-Surface {
    param([string] $Executable, [string[]] $Arguments, [string] $InputFile, [string] $Label)
    $stdout = "out/$Label.txt"
    $stderr = "out/$Label-errors.txt"
    $launch = @{
        FilePath = $Executable; WorkingDirectory = (Get-Location).Path
        RedirectStandardInput = $InputFile; RedirectStandardOutput = $stdout; RedirectStandardError = $stderr
        WindowStyle = 'Hidden'; Wait = $true; PassThru = $true
    }
    if ($Arguments.Count) { $launch.ArgumentList = $Arguments }
    $run = Start-Process @launch
    if ($run.ExitCode -ne 0) { throw "$Label failed: $(Get-Content $stderr -Raw)" }
    Get-Content $stdout
}

Push-Location $PSScriptRoot
try {
    if ($LogicalCpu -ge 0) {
        $mask = [long]1 -shl $LogicalCpu
        $allowed = $process.ProcessorAffinity
        if (($allowed.ToInt64() -band $mask) -eq 0) { throw "Logical CPU $LogicalCpu is unavailable" }
        $process.ProcessorAffinity = [IntPtr]$mask
        $previousAffinity = $allowed
    }
    $env:PATH = (Split-Path -Parent $GnuCompiler) + ';' + $previousPath
    $env:GLOBALSZ = '524288'
    New-Item -ItemType Directory -Force out | Out-Null
    & cl.exe /nologo /std:c++20 /utf-8 /O2 /EHsc /W4 /WX /Foout/ /Feout/native-codegen.exe native_codegen.cpp logic.cpp
    if ($LASTEXITCODE -ne 0) { throw 'Code generator build failed' }
    & ./out/native-codegen.exe out/native-surface.cpp native-left.pl native-right.pl native-surface.pl
    if ($LASTEXITCODE -ne 0) { throw 'Native module generation failed' }
    & cl.exe /nologo /std:c++20 /utf-8 /O2 /Ob3 /GL /EHsc /W4 /WX /I. /Foout/ /Feout/native-surface.exe native_bench.cpp native_runtime.cpp native_terms.cpp native_atoms.cpp native_io.cpp out/native-surface.cpp /link /LTCG
    if ($LASTEXITCODE -ne 0) { throw 'Native surface build failed' }

    # GNU has a global namespace. Prefix the definitions and the references in this fixture.
    & {
        foreach ($side in 'left', 'right') {
            Get-Content "native-$side.pl" | Where-Object { $_ -notmatch '^:- module' } | ForEach-Object {
                $_ -replace '\b(score|loop|secret|meta_score|remember|stored|cache|token)\b', ('{0}_$1' -f $side)
            }
        }
        Get-Content native-surface.pl | Where-Object { $_ -notmatch '^:- use_module' } | ForEach-Object {
            $_ -replace 'left_scores:', 'left_' -replace 'right_scores:', 'right_' -replace '\bscore(?=\()', 'left_score' -replace '\btoken(?=\()', 'left_token'
        }
    } | Set-Content out/surface-flat.pl -Encoding ascii
    # GNU guarantees initializer order within one source file.
    $flattened = @(Get-Content out/surface-flat.pl)
    ($flattened + ':- initialization((surface_main(real_time) -> halt ; halt(1))).') |
        Set-Content out/surface-entry.pl -Encoding ascii
    ($flattened + ':- initialization((surface_output(run,X),write(X),nl,surface_file(gnu,Y),write(Y),nl -> halt ; halt(1))).') |
        Set-Content out/surface-io-entry.pl -Encoding ascii
    & $GnuCompiler --no-top-level -o out/surface-gnu.exe out/surface-entry.pl native-surface-driver.pl
    if ($LASTEXITCODE -ne 0) { throw 'GNU benchmark build failed' }
    & $GnuCompiler --no-top-level -o out/surface-gnu-io.exe out/surface-io-entry.pl
    if ($LASTEXITCODE -ne 0) { throw 'GNU output build failed' }

    $iterations = [ordered]@{
        modules = 12000; lists = 8000; splits = 12000; codes = 5000; terms = 5000; write_terms = 4000
        grammar = 12000; meta_more = 16000; file_stream = 150; collection = 12000
        iso_float = 8000; iso_terms = 12000; iso_sets = 6000
        iso_atoms = 15000; iso_stream_options = 150
    }
    $expected = @{
        modules = @(3840); lists = @(111,111); splits = @(3,1,3,7,5); codes = @(65); terms = @(7); write_terms = @(7)
        grammar = @(136); meta_more = @(234); file_stream = @(79); collection = @(18)
        iso_float = @(37); iso_terms = @(11); iso_sets = @(348)
        iso_atoms = @(3); iso_stream_options = @(255)
    }
    $checks = [ordered]@{
        module_names = @(46); module_meta = @(7); qualified_meta = @(7); module_dynamic = @(89);
        member_order = @(3,1,3); memberchk_first = @(3); reverse_input = @(1,2,3);
        length_build = @(8); select_order = @(3,2)
        call_more = @(234); qualified_more = @(7); grammar_prefix = @(7); grammar_choice = @(0,7)
        grammar_generate = @(9); grammar_condition = @(8); grammar_cut = @(8); grammar_variable = @(8)
        grammar_negation = @(8); grammar_runtime_negation = @(7); once_retry = @(7)
        negation_undo = @(8); negation_exception = @(9); non_unifiable_undo = @(8)
        collection_order = @(4,2,4); collection_empty = @(7); collection_variables = @(78)
        collection_exception = @(9); copy_sharing = @(7)
        iso_float_literals = @(13); iso_float_runtime = @(3); iso_float_index = @(7)
        iso_static_ops = @(7); iso_runtime_ops = @(13); iso_reflection = @(9); iso_identity = @(8)
        iso_occurs_check = @(7); iso_term_error = @(9); iso_bag_groups = @(14,14,18,28,23,28)
        iso_bag_exists = @(8,4,3,4,8,8); iso_set_groups = @(14,18,23,28); iso_set_empty = @(7)
        iso_bag_alias = @(8)
        iso_atom_splits = @(0,1,2,3); iso_atom_same_split = @(2); iso_sub_atom_occurrences = @(13,33)
        iso_sub_atom_order = @(2,11,20,101,110,200); iso_atom_chars_codes = @(125); iso_number_chars_codes = @(55)
        iso_atom_type_error = @(7); iso_char_type_error = @(8); iso_binary_stream = @(255); iso_stream_alias = @(7)
        iso_stream_eof_error = @(9); iso_closed_stream_error = @(8)
        iso_database_reflection = @(7); iso_database_recreate = @(8); iso_runtime_consult = @(8)
        iso_read_options = @(42); iso_sort_terms = @(124); iso_repeat_cut = @(7)
        iso_bit_arithmetic = @(56); iso_double_quotes = @(65); iso_quote_flag = @(66)
        iso_lexical_constants = @(207); iso_static_conversion = @(7); iso_stream_conversion = @(107)
        iso_invalid_callable = @(7); iso_invalid_evaluable = @(8); iso_code_error_preserves_input = @(65)
        iso_initialization_order = @(5,6); iso_flag_rounding = @(-2); iso_flag_value_instantiation = @(7)
        iso_flag_name_type = @(8); iso_flag_limits = @(7); iso_operator_priority_error = @(9)
        pattern_body_binding = @(7); pattern_body_rollback = @(13)
        collection_mixed_answers = @(9); collection_short_set = @(8)
    }
    $nativeArguments = @('--bench', 'surface_case') +
        @(foreach ($case in $iterations.Keys) { $case; [string]$iterations[$case] })
    $codes = 1 + 7 * $iterations.codes
    $terms = 1 + 7 * $iterations.terms
    (('A' * $codes) + ("packet(7,[1,2])." + [char]10) * $terms) |
        Set-Content -NoNewline -Encoding ascii out/surface-input.txt
    @('Aitem(Shared,Shared).', 'fresh_atom.') | Set-Content -Encoding ascii out/surface-io-input.txt
    '' | Set-Content -NoNewline -Encoding ascii out/surface-empty.txt
    $checksum = @{}
    foreach ($case in $iterations.Keys) {
        $acc = 0
        for ($i = 0; $i -lt $iterations[$case]; ++$i) {
            foreach ($value in $expected[$case]) { $acc = ($acc * 33 + $value + 1) % 1000003 }
        }
        $checksum[$case] = [string]$acc
    }
    $allRows = foreach ($engine in 'SWI', 'GNU native', 'C++ native') {
        Write-Host "Running $engine"
        $tag = 'surface-' + $engine.Replace(' ', '-')
        switch ($engine) {
            'SWI' {
                $lines = @(Invoke-Surface $Swi @('-q','-f','none','-O','-s','native-surface.pl','-s',
                    'native-surface-driver.pl','-g','surface_main(walltime),halt','-t','halt(1)') out/surface-input.txt $tag)
                $io = @(Invoke-Surface $Swi @('-q','-f','none','-O','-s','native-surface.pl','-g',
                    'surface_output(run,X),write(X),nl,surface_file(swi,Y),write(Y),nl,halt','-t','halt(1)') out/surface-io-input.txt "$tag-io")
            }
            'GNU native' {
                $lines = @(Invoke-Surface ./out/surface-gnu.exe @() out/surface-input.txt $tag)
                $io = @(Invoke-Surface ./out/surface-gnu-io.exe @() out/surface-io-input.txt "$tag-io")
            }
            'C++ native' {
                $lines = @(Invoke-Surface ./out/native-surface.exe $nativeArguments out/surface-input.txt $tag)
                $io = @(Invoke-Surface ./out/native-surface.exe @('surface_output','run') out/surface-io-input.txt "$tag-io")
                $io += @(Invoke-Surface ./out/native-surface.exe @('surface_file','cpp') out/surface-empty.txt "$tag-file")
            }
        }
        if ($io.Count -ne 4 -or $io[0] -ne "'two words' [7,2]" -or $io[1] -ne 'fresh_atom' -or
            $io[2] -ne '7' -or $io[3] -ne '79') {
            throw "$engine output differs: $io"
        }
        if (@($lines | Where-Object { $_ -eq 'packet([1,2],a)' }).Count -ne 1 + 7 * $iterations.write_terms) {
            throw "$engine returned an unexpected number of printed terms"
        }
        foreach ($case in $checks.Keys) {
            $values = $checks[$case] -join ','
            if ($engine -eq 'GNU native' -and $case -eq 'collection_exception') { $values = '1,9' }
            if ($engine -eq 'SWI' -and $case -eq 'iso_code_error_preserves_input') { $values = '-1' }
            if ($engine -eq 'C++ native') {
                $answers = @(Invoke-Surface ./out/native-surface.exe @('surface_check',$case) out/surface-empty.txt "$tag-$case")
                Write-CompatibilityResult surface $case $engine ($answers -join ',') $values
                if (($answers -join ',') -ne $values) { throw "$engine answers differ for $case" }
            } else {
                Write-CompatibilityResult surface $case $engine (Get-CompatibilityAnswers $lines "check,$case") $values
                if ($lines -notcontains "check,$case,$values") { throw "$engine answers differ for $case" }
            }
        }
        $rows = @($lines | Where-Object { $_ -like 'result,*' } |
            ConvertFrom-Csv -Header marker, work, sample, iterations, ms, check)
        if ($rows.Count -ne 7 * $iterations.Count) { throw "$engine returned an unexpected sample count" }
        foreach ($case in $iterations.Keys) {
            Write-CompatibilityResult surface-workload $case $engine (Get-CompatibilityAnswers $lines "answers,$case") ($expected[$case] -join ',')
            if ($lines -notcontains "answers,$case,$($expected[$case] -join ',')") {
                throw "$engine returned unexpected workload answers for $case"
            }
            $samples = @($rows | Where-Object work -eq $case)
            if (($samples.sample -join ',') -ne '1,2,3,4,5,6,7' -or
                ($samples.check -ne $checksum[$case]).Count -gt 0 -or
                ($samples.iterations -ne [string]$iterations[$case]).Count -gt 0) {
                throw "$engine returned unexpected measurements for $case"
            }
        }
        $rows | Select-Object @{n='engine'; e={$engine}}, work, sample, iterations, ms, check
    }
    $query = @(& ./out/native-surface.exe --query "consult('native-consult-fixture.pl'), loaded_score(X).")
    if ($LASTEXITCODE -ne 0 -or ($query -join ',') -ne 'X = 8.') { throw 'Native query mode failed' }
    $repl = @(@('assertz(iso_prompt(ok)).', 'iso_prompt(X).', 'halt.') | & ./out/native-surface.exe --repl)
    if ($LASTEXITCODE -ne 0 -or $repl -notcontains '?- true.' -or $repl -notcontains '?- X = ok.') {
        throw 'Native REPL failed to retain dynamic predicates between queries'
    }
    & ./out/native-surface.exe --query 'halt(3).'
    if ($LASTEXITCODE -ne 3) { throw 'Native halt/1 failed to return the requested status' }
    & ./out/native-surface.exe --query 'set_prolog_flag(unknown,fail), \+ surface_unknown_probe, current_prolog_flag(unknown,fail).'
    if ($LASTEXITCODE -ne 0) { throw 'Native unknown flag failed' }
    & ./out/native-surface.exe --query 'findall(C,(atom_codes(A,[1046,128578]),atom_length(A,2),sub_atom(A,1,1,0,B),char_code(B,C)),[128578]).' | Out-Null
    if ($LASTEXITCODE -ne 0) { throw 'Native UTF-8 atom handling failed' }
    @('surface_partial_consult(7).', 'broken(.') | Set-Content out/surface-invalid-consult.pl -Encoding ascii
    & ./out/native-surface.exe --query "catch(consult('out/surface-invalid-consult.pl'),error(syntax_error(_),_),true), \+ current_predicate(surface_partial_consult/1)."
    if ($LASTEXITCODE -ne 0) { throw 'Native consult did not roll back a malformed file' }
    $allRows | Export-Csv out/surface-results.csv -NoTypeInformation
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
    $summary | Export-Csv out/surface-summary.csv -NoTypeInformation
    $summary | Format-Table -AutoSize
} finally {
    Pop-Location
    $env:PATH = $previousPath
    $env:GLOBALSZ = $previousGlobalSize
    if ($null -ne $previousAffinity) { $process.ProcessorAffinity = $previousAffinity }
}
