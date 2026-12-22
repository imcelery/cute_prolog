$ErrorActionPreference = 'Stop'
$directory = New-Item -ItemType Directory -Force "$PSScriptRoot/../.tools"
$packages = @(
    @{
        Name = 'swi'
        Url = 'https://www.swi-prolog.org/download/stable/bin/swipl-11.0.3-1.x64.exe'
        Sha = '280820DF2BE086467006D930E7C9A0BC5C9BAAF3697187806AA77B38AD452EFF'
        File = 'bin/swipl.exe'
    },
    @{
        Name = 'gnu'
        Url = 'https://www.gprolog.org/setup-gprolog-1.5.0-msvc-x64.exe'
        Sha = 'F6D3CE18FC739377CF002E53A9A660B1DDE62AC94B8EF95587A46B466A16735A'
        File = 'bin/gplc.exe'
    }
)
foreach ($package in $packages) {
    $target = Join-Path $directory.FullName $package.Name
    $installer = Join-Path $directory.FullName "$($package.Name)-reference.exe"
    Invoke-WebRequest -Uri $package.Url -OutFile $installer -MaximumRetryCount 3
    if ((Get-FileHash -LiteralPath $installer -Algorithm SHA256).Hash -ne $package.Sha) {
        throw "Installer checksum mismatch for $($package.Name)"
    }
    $arguments = if ($package.Name -eq 'swi') {
        "/S /D=$target"
    } else {
        '/VERYSILENT /SUPPRESSMSGBOXES /NORESTART /SP- /NOICONS /DIR="{0}"' -f $target
    }
    $process = Start-Process -FilePath $installer -ArgumentList $arguments -Wait -PassThru -WindowStyle Hidden
    if ($process.ExitCode -ne 0 -or !(Test-Path (Join-Path $target $package.File) -PathType Leaf)) {
        throw "Install failed for $($package.Name), exit $($process.ExitCode)"
    }
}
