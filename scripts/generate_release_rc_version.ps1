param(
    [Parameter(Mandatory = $false)]
    [string]$HeaderPath = 'include/ami_lib_gate_version.h',

    [Parameter(Mandatory = $false)]
    [string]$OutputPath = 'scripts/tmp/ami_lib_gate_release_version.rcinc',

    [Parameter(Mandatory = $false)]
    [string]$OriginalFilename = 'ami-lib-gate-release.exe'
)

$ErrorActionPreference = 'Stop'

$repoRoot = Split-Path -Parent $PSScriptRoot

if ([System.IO.Path]::IsPathRooted($HeaderPath)) {
    $resolvedHeaderPath = $HeaderPath
} else {
    $resolvedHeaderPath = Join-Path $repoRoot $HeaderPath
}

if ([System.IO.Path]::IsPathRooted($OutputPath)) {
    $resolvedOutputPath = $OutputPath
} else {
    $resolvedOutputPath = Join-Path $repoRoot $OutputPath
}

if (-not (Test-Path -LiteralPath $resolvedHeaderPath)) {
    throw "Version header not found: $resolvedHeaderPath"
}

$content = Get-Content -LiteralPath $resolvedHeaderPath -Raw -Encoding Ascii

function Get-DefineValue {
    param(
        [string]$Text,
        [string]$Name
    )

    $pattern = '(?m)^#define\s+' + [regex]::Escape($Name) + '\s+(.+?)\s*$'
    $match = [regex]::Match($Text, $pattern)
    if (-not $match.Success) {
        throw "Missing define: $Name"
    }

    return $match.Groups[1].Value.Trim()
}

$major = Get-DefineValue -Text $content -Name 'AMI_LIB_GATE_VERSION_MAJOR'
$minor = Get-DefineValue -Text $content -Name 'AMI_LIB_GATE_VERSION_MINOR'
$patch = Get-DefineValue -Text $content -Name 'AMI_LIB_GATE_VERSION_PATCH'
$build = Get-DefineValue -Text $content -Name 'AMI_LIB_GATE_BUILD_NUMBER'
$versionString = Get-DefineValue -Text $content -Name 'AMI_LIB_GATE_VERSION_STRING'

$versionLiteral = ($versionString.Trim('"') + ' build ' + $build)
$originalFilenameLeaf = Split-Path -Leaf $OriginalFilename
$rcContent = '#define AMI_LIB_GATE_RC_FILEVERSION ' + ($major + ',' + $minor + ',' + $patch + ',' + $build) + "`r`n" +
    '#define AMI_LIB_GATE_RC_VERSION_STRING "' + $versionLiteral + '"' + "`r`n" +
    '#define AMI_LIB_GATE_RC_ORIGINAL_FILENAME "' + $originalFilenameLeaf + '"' + "`r`n"

$outputDir = Split-Path -Parent $resolvedOutputPath
if ($outputDir -and -not (Test-Path -LiteralPath $outputDir)) {
    New-Item -ItemType Directory -Path $outputDir | Out-Null
}

[System.IO.File]::WriteAllText($resolvedOutputPath, $rcContent + [Environment]::NewLine, [System.Text.Encoding]::ASCII)