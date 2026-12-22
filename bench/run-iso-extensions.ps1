param(
    [string] $Native = "$PSScriptRoot/out/prolog.exe",
    [string] $Compiled,
    [string] $Swi = "$PSScriptRoot/../.tools/swi/bin/swipl.exe",
    [switch] $NativeOnly
)

$ErrorActionPreference = 'Stop'
. "$PSScriptRoot/compat-result.ps1"
$Native = (Resolve-Path -LiteralPath $Native).Path
if (!$NativeOnly) { $Swi = (Resolve-Path -LiteralPath $Swi).Path }
if ($Compiled) { $Compiled = (Resolve-Path -LiteralPath $Compiled).Path }

Push-Location $PSScriptRoot
try {
    New-Item -ItemType Directory -Force out | Out-Null
    'broken(.' | Set-Content out/iso-extension-invalid.pl -Encoding ascii
    ('big(' + ('0,' * 65535) + '0).') | Set-Content out/iso-extension-arity.pl -Encoding ascii
    @(
        ':- module(iso_extension_rollback, [present/0]).',
        ':- use_module(''../native-import-dependency.pl'',[private_dependency/1]).',
        'present.'
    ) | Set-Content out/iso-extension-import-error.pl -Encoding ascii
    @(
        ':- module(iso_extension_init_errors,[kept/1]).',
        ':- dynamic(kept/1).',
        ':- initialization(fail).',
        ':- initialization(throw(probe)).',
        ':- initialization((assertz(kept(1));assertz(kept(2)))).'
    ) | Set-Content out/iso-extension-init-errors.pl -Encoding ascii
    $checks = [ordered]@{
        Imports = "use_module('native-import-fixture.pl',[runtime_value/1]), use_module('native-import-fixture.pl',[runtime_value/1]), current_predicate(runtime_value/1), findall(X,runtime_value(X),[9]), \+ current_predicate(dependency_value/1)"
        Utf8 = "open('out/iso-utf8-roundtrip.pl',write,W,[encoding(utf8),bom(true)]), put_code(W,1046), put_code(W,233), close(W), open('out/iso-utf8-roundtrip.pl',read,R,[encoding(utf8)]), stream_property(R,encoding(utf8)), stream_property(R,position(P)), peek_code(R,1046), get_code(R,1046), get_code(R,233), set_stream_position(R,P), get_code(R,1046), close(R)"
        Utf16 = "open('out/iso-utf16-roundtrip.pl',write,W,[encoding(unicode_le),bom(true)]), atom_codes(A,[1046]), writeq(W,A), put_code(W,46), nl(W), close(W), open('out/iso-utf16-roundtrip.pl',read,R,[encoding(unicode_le)]), read(R,A), close(R)"
        Latin1 = "open('out/iso-latin1-roundtrip.pl',write,W,[encoding(iso_latin_1)]), put_code(W,233), close(W), open('out/iso-latin1-roundtrip.pl',read,R,[encoding(iso_latin_1)]), get_code(R,233), get_code(R,-1), close(R)"
        Escapes = "open('out/iso-escapes.pl',write,W), write(W,'\'a\\q\'.'), nl(W), close(W), set_prolog_flag(character_escapes,false), open('out/iso-escapes.pl',read,R), read(R,A), close(R), atom_codes(A,[97,92,113])"
        SyntaxFailure = "open('out/iso-extension-invalid.pl',read,R), \+ read_term(R,_,[syntax_errors(quiet)]), close(R)"
        OperatorsReexportInit = "use_module('native-ops-client.pl'), current_op(450,xfy,joins_with), \+ current_op(500,yfx,extra_join), findall(X,client_value(X),[10]), findall(Y,bridge_value(Y),[9]), findall(Z,next_value(Z),[8]), \+ current_predicate(other_value/1), use_module('native-ops-client.pl'), findall(R,client_value(R),[10])"
        SelectiveOperators = "use_module('native-ops-client.pl',[op(450,xfy,joins_with),client_value/1]), current_op(450,xfy,joins_with), client_value(10), \+ current_predicate(next_value/1)"
        InitializationErrors = "use_module('out/iso-extension-init-errors.pl'), findall(X,kept(X),[1]), use_module('out/iso-extension-init-errors.pl'), findall(Y,kept(Y),[1]), consult('out/iso-extension-init-errors.pl'), findall(Z,kept(Z),[1,1])"
        ConversionTable = "char_code(A,945), char_code(B,946), char_conversion(A,B), current_char_conversion(A,B)"
    }
    $nativeChecks = [ordered]@{
        ImportRollback = "catch(use_module('out/iso-extension-import-error.pl'),error(existence_error(procedure,private_dependency/1),_),true), \+ current_predicate(present/0), \+ current_predicate(native_import_dependency:dependency_value/1)"
        Utf16Supplementary = "open('out/iso-utf16be-roundtrip.pl',write,W,[encoding(unicode_be),bom(true)]), put_code(W,128578), close(W), open('out/iso-utf16be-roundtrip.pl',read,R), stream_property(R,encoding(unicode_be)), peek_code(R,128578), get_code(R,128578), close(R)"
        AppendBom = "open('out/iso-append-bom.pl',write,W,[encoding(utf8),bom(true)]), put_code(W,65), close(W), open('out/iso-append-bom.pl',append,A,[encoding(utf8),bom(true)]), put_code(A,66), close(A), open('out/iso-append-bom.pl',read,R), get_code(R,65), get_code(R,66), get_code(R,-1), close(R)"
        Utf8Malformed = "open('out/iso-utf8-invalid.pl',write,W,[type(binary)]), put_byte(W,195), close(W), open('out/iso-utf8-invalid.pl',read,R,[encoding(utf8)]), catch(get_code(R,_),error(representation_error(character_code),_),Caught=yes), Caught==yes, close(R)"
        ReadOverflow = "open('out/iso-overflow.pl',write,W), write(W,'2147483648.'), nl(W), close(W), open('out/iso-overflow.pl',read,R), catch(read(R,_),error(representation_error(max_integer),_),Caught=yes), Caught==yes, close(R)"
        ReadUnderflow = "open('out/iso-underflow.pl',write,W), write(W,'-0x80000000. -0x80000001.'), nl(W), close(W), open('out/iso-underflow.pl',read,R), read(R,-2147483648), catch(read(R,_),error(representation_error(min_integer),_),Caught=yes), Caught==yes, close(R)"
        ReadArity = "open('out/iso-extension-arity.pl',read,R), catch(read(R,_),error(representation_error(max_arity),_),Caught=yes), Caught==yes, close(R)"
        PropertyError = "catch(stream_property(user_input,mode(a,b)),error(domain_error(stream_property,mode(a,b)),_),Caught=yes), Caught==yes"
        AssertionRollback = "catch(assertz((edge_bad_body :- 7)),error(type_error(callable,7),_),Caught=yes), Caught==yes, \+ current_predicate(edge_bad_body/0)"
        UnicodeSource = "use_module('native-unicode-fixture.pl'), findall(C,(unicode_token(T),atom_codes(T,C)),[[97],[946],[945]])"
        UnicodeRead = "open('out/iso-unicode-conversion.pl',write,W,[encoding(utf8)]), put_code(W,945), put_code(W,948), nl(W), writeq(W,('\u03b1')), put_code(W,948), nl(W), close(W), char_code(A,945), char_code(Dot,948), char_conversion(A,a), char_conversion(Dot,'.'), set_prolog_flag(char_conversion,on), open('out/iso-unicode-conversion.pl',read,R), read(R,a), read(R,A), close(R), set_prolog_flag(char_conversion,off)"
        ConversionSnapshot = "char_code(A,945), char_code(B,946), char_conversion(A,p), char_conversion(B,q), findall(C,(current_char_conversion(C,_),char_conversion(B,B)),[A,B]), \+ current_char_conversion(B,q)"
        InvalidFlagValue = "catch(set_prolog_flag(double_quotes,invalid_value),error(domain_error(flag_value,double_quotes+invalid_value),_),Caught=yes), Caught==yes"
        ReadOnlyFlag = "current_prolog_flag(bounded,true), catch(set_prolog_flag(bounded,false),error(permission_error(modify,flag,bounded),_),Caught=yes), Caught==yes"
        ReadOnlyFlagInvalidValue = "catch(set_prolog_flag(max_integer,bad),error(domain_error(flag_value,max_integer+bad),_),Caught=yes), Caught==yes"
    }
    foreach ($case in $checks.Keys) {
        $goal = $checks[$case]
        & $Native --query "$goal." | Out-Null
        Write-CompatibilityResult extensions $case CUTE $LASTEXITCODE 0
        if ($LASTEXITCODE -ne 0) { throw "Native extension check failed for $case" }
        if ($NativeOnly) {
            Write-Host "$case passed on C++"
        } else {
            & $Swi -q -f none -g "($goal),halt" -t 'halt(1)'
            Write-CompatibilityResult extensions $case SWI $LASTEXITCODE 0
            if ($LASTEXITCODE -ne 0) { throw "SWI extension check failed for $case" }
            Write-Host "$case passed on C++ and SWI"
        }
    }
    foreach ($case in $nativeChecks.Keys) {
        & $Native --query "$($nativeChecks[$case])." | Out-Null
        Write-CompatibilityResult extensions $case CUTE $LASTEXITCODE 0
        if ($LASTEXITCODE -ne 0) { throw "Native boundary check failed for $case" }
        Write-Host "$case passed on C++"
    }
    $bytes = [System.IO.File]::ReadAllBytes((Resolve-Path 'out/iso-utf16be-roundtrip.pl').Path)
    if ([System.BitConverter]::ToString($bytes) -ne 'FE-FF-D8-3D-DE-42') { throw 'UTF-16BE bytes differ' }
    if ($Compiled) {
        $goal = 'native_ops_client:client_value(10), native_ops_client:current_op(450,xfy,joins_with), native_ops_client:next_value(8), findall(C,(native_unicode_fixture:unicode_token(T),atom_codes(T,C)),[[97],[946],[945]])'
        & $Compiled --query "$goal." | Out-Null
        Write-CompatibilityResult extensions AOT CUTE $LASTEXITCODE 0
        if ($LASTEXITCODE -ne 0) { throw 'AOT operators, reexports, initialization or Unicode conversion failed' }
        Write-Host 'AOT operators, reexports, initialization and Unicode conversion passed on C++'
    }
} finally {
    Pop-Location
}
