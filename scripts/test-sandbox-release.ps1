[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)][string]$PackageRoot,
    [AllowEmptyString()][string]$FixtureRoot = '',
    [Parameter(Mandatory = $true)][string]$WorkRoot,
    [string]$ExecutablePath = (Join-Path $PackageRoot 'ami-lib-gate.exe')
)

$ErrorActionPreference = 'Stop'
foreach ($path in @($ExecutablePath, (Join-Path $PackageRoot 'assigns.ini'))) {
    if (-not (Test-Path -LiteralPath $path -PathType Leaf)) {
        throw "Release package is missing: $path"
    }
}
$exe = (Get-Item -LiteralPath $ExecutablePath).FullName

function Assert-CliResult {
    param([string[]]$Arguments, [int]$ExitCode, [string]$Pattern)

    # Windows PowerShell wraps native stderr in error records even for expected failures.
    $ErrorActionPreference = 'Continue'
    $PSNativeCommandUseErrorActionPreference = $false
    $output = (& $exe @Arguments 2>&1) -join "`n"
    $actualExitCode = $LASTEXITCODE
    if ($actualExitCode -ne $ExitCode -or $output -notmatch $Pattern) {
        throw "ami-lib-gate $Arguments`: expected exit $ExitCode and /$Pattern/, got exit ${actualExitCode}:`n$output"
    }
}

$amigaRoot = Join-Path $WorkRoot 'guest files'
$envDir = Join-Path $amigaRoot 'T'
New-Item -ItemType Directory -Path $envDir -Force | Out-Null

# HUNK_HEADER, one HUNK_CODE longword (MOVEQ #7,D0; RTS), HUNK_END.
[byte[]]$hunk = @(
    0, 0, 3, 0xF3,  0, 0, 0, 0,  0, 0, 0, 1,  0, 0, 0, 0,
    0, 0, 0, 0,     0, 0, 0, 1,  0, 0, 3, 0xE9,  0, 0, 0, 1,
    0x70, 7, 0x4E, 0x75,  0, 0, 3, 0xF2
)
[System.IO.File]::WriteAllBytes((Join-Path $envDir 'return seven'), $hunk)

Push-Location -LiteralPath $WorkRoot
try {
    Assert-CliResult -Arguments @('--version') -ExitCode 0 -Pattern 'AmiLibGate\s+v\d+\.\d+\.\d+\b'
    Assert-CliResult -Arguments @('--amiga', $amigaRoot, '--no-color', 'exe', 'ENV:return seven') `
        -ExitCode 0 -Pattern 'exit_code=7\b'
    Assert-CliResult -Arguments @('--amiga', $amigaRoot, '--no-color', 'exe', 'ENV:missing') `
        -ExitCode 1 -Pattern '\[exe\] load failed:.*missing\b'
}
finally {
    Pop-Location
}

Write-Host 'AmiLibGate package smoke checks passed.'
