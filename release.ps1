param(
    [ValidateSet('no', 'yes')]
    [string]$Upx = 'no',

    [string]$OutputPath = 'dist',

    [switch]$RunReleaseTests,

    [ValidateSet('none', 'smoke', 'full')]
    [string]$E2E = 'none'
)

$ErrorActionPreference = 'Stop'

$repoRoot = $PSScriptRoot
Set-Location $repoRoot
$smokeScript = Join-Path $repoRoot 'scripts\test-sandbox-release.ps1'
if ($E2E -eq 'smoke' -and -not (Test-Path -LiteralPath $smokeScript -PathType Leaf)) {
    throw "Host E2E smoke runner was not found: $smokeScript"
}
if ($E2E -eq 'full') {
    $e2eRoot = $repoRoot
    if (-not (Test-Path -LiteralPath (Join-Path $e2eRoot 'pytest.ini') -PathType Leaf)) {
        $e2eRoot = [IO.Path]::GetFullPath((Join-Path $repoRoot "..\..\private\$(Split-Path -Leaf $repoRoot)"))
    }
    if (-not (Test-Path -LiteralPath (Join-Path $e2eRoot 'tests_e2e\fixtures') -PathType Container) -or
        -not (Test-Path -LiteralPath (Join-Path $e2eRoot 'pytest.ini') -PathType Leaf)) {
        throw "Full E2E requires the private AmiLibGate checkout and fixtures. Looked in: $e2eRoot"
    }
    $e2ePython = Join-Path $e2eRoot '.venv\Scripts\python.exe'
    if (-not (Test-Path -LiteralPath $e2ePython -PathType Leaf)) {
        throw "Full E2E requires $e2ePython with requirements-test.txt installed."
    }
}
. (Join-Path $repoRoot 'scripts\version-common.ps1')
Invoke-VersionedAction -RepoRoot $repoRoot -GeneratedPaths 'include\ami_lib_gate_version.h' -Action {
param($releaseMetadata)

$resolvedDistDir = if ([System.IO.Path]::IsPathRooted($OutputPath)) {
    [System.IO.Path]::GetFullPath($OutputPath)
} else {
    [System.IO.Path]::GetFullPath((Join-Path $repoRoot $OutputPath))
}

if ($repoRoot.Equals($resolvedDistDir.TrimEnd('\'), [StringComparison]::OrdinalIgnoreCase) -or
    $repoRoot.StartsWith($resolvedDistDir.TrimEnd('\') + '\', [StringComparison]::OrdinalIgnoreCase)) {
    throw 'Release OutputPath must not be the repository root or one of its parent directories.'
}
New-Item -ItemType Directory -Path $resolvedDistDir -Force | Out-Null

$variants = @(
    @{ Compiler = 'clang'; Toolchain = 'mingw-ucrt'; Arch = 'win64'; Optimization = 'sse2'; Output = 'ami-lib-gate.exe' },
    @{ Compiler = 'clang'; Toolchain = 'mingw-msvcrt'; Arch = 'win32'; Optimization = 'sse2'; Output = 'ami-lib-gate-win32.exe' },
    @{ Compiler = 'clang'; Toolchain = 'mingw-ucrt'; Arch = 'win64'; Optimization = 'sse42'; Output = 'ami-lib-gate-sse42.exe' },
    @{ Compiler = 'clang'; Toolchain = 'mingw-ucrt'; Arch = 'win64'; Optimization = 'avx2'; Output = 'ami-lib-gate-avx2.exe' }
)

$buildPs1 = Join-Path $repoRoot 'build.ps1'
$upxExe = Join-Path $repoRoot 'build\upx.exe'
$releaseVersion = $null
if ($Upx -eq 'yes' -and -not (Test-Path -LiteralPath $upxExe -PathType Leaf)) {
    throw 'UPX requested, but build\upx.exe is missing.'
}

foreach ($variant in $variants) {
    $baseName = [IO.Path]::GetFileNameWithoutExtension($variant.Output)
    foreach ($name in @($variant.Output, "$baseName-upx.exe")) {
        $path = Join-Path $resolvedDistDir $name
        if (Test-Path -LiteralPath $path -PathType Leaf) {
            Remove-Item -LiteralPath $path -Force
        }
    }
}

function Test-ReleaseExecutable {
    param([string]$Path)

    if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) {
        throw "Release executable is missing: $Path"
    }
    $output = & $Path --version 2>&1
    if ($LASTEXITCODE -ne 0 -or ($output -join "`n") -notmatch 'AmiLibGate\s+v(\d+\.\d+\.\d+)\b') {
        throw "Release smoke test failed for ${Path}: $output"
    }
    return $Matches[1]
}

function Get-ReleaseChecksums {
    param([Parameter(Mandatory = $true)][string]$Directory)

    $root = (Resolve-Path -LiteralPath $Directory).Path.TrimEnd('\', '/')
    Get-ChildItem -LiteralPath $root -File -Recurse |
    Where-Object { $_.FullName -ine (Join-Path $root 'SHA256SUMS.txt') } |
    Sort-Object FullName | ForEach-Object {
        $relativePath = $_.FullName.Substring($root.Length + 1).Replace('\', '/')
        '{0}  {1}' -f (Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash.ToLowerInvariant(), $relativePath
    }
}

foreach ($variant in $variants) {
    $targetPath = Join-Path $resolvedDistDir $variant.Output
    $buildParams = @{
        BuildType    = 'release'
        Compiler     = $variant.Compiler
        Toolchain    = $variant.Toolchain
        Arch         = $variant.Arch
        Optimization = $variant.Optimization
        OutputPath   = $targetPath
        Upx          = $Upx
        VersionMetadata = $releaseMetadata
    }
    Write-Host ("[release] Building {0} {1}/{2} -> {3}" -f $variant.Compiler, $variant.Arch, $variant.Optimization, $targetPath)

    & $buildPs1 @buildParams
    if ($LASTEXITCODE -ne 0) {
        throw "Release build failed for $($variant.Compiler) $($variant.Arch)/$($variant.Optimization)."
    }

    $version = Test-ReleaseExecutable -Path $targetPath
    Assert-VersionIdentity -ExePath $targetPath -Metadata $releaseMetadata
    if ($Upx -eq 'yes') {
        Assert-VersionIdentity -ExePath ($targetPath -replace '\.exe$', '-upx.exe') -Metadata $releaseMetadata
    }
    if ($releaseVersion -and $version -ne $releaseVersion) {
        throw "Release version mismatch: $version != $releaseVersion."
    }
    $releaseVersion = $version

    if ($Upx -eq 'yes') {
        $nameNoExt = [System.IO.Path]::GetFileNameWithoutExtension($targetPath)
        $ext = [System.IO.Path]::GetExtension($targetPath)
        $upxOutput = Join-Path $resolvedDistDir "$nameNoExt-upx$ext"
        if ((Test-ReleaseExecutable -Path $upxOutput) -ne $releaseVersion) {
            throw "UPX release version mismatch for $upxOutput."
        }
    }
}

$manifestPath = Join-Path $repoRoot 'release-packages.psd1'
$manifest = Import-PowerShellDataFile -LiteralPath $manifestPath
foreach ($pattern in ($manifest.Common | Where-Object { $_ -ne 'docs\RELEASES.md' })) {
    $files = @(Get-Item -Path (Join-Path $repoRoot $pattern) -Force | ForEach-Object {
        if ($_.PSIsContainer) { Get-ChildItem -LiteralPath $_.FullName -File -Recurse -Force }
        else { $_ }
    })
    if ($files.Count -eq 0) { throw "No release assets match: $pattern" }
    foreach ($file in $files) {
        $relativePath = $file.FullName.Substring($repoRoot.Length + 1)
        $outputFile = Join-Path $resolvedDistDir $relativePath
        New-Item -ItemType Directory -Path (Split-Path -Parent $outputFile) -Force | Out-Null
        Copy-Item -LiteralPath $file.FullName -Destination $outputFile -Force
    }
}
$testBinary = Join-Path $resolvedDistDir 'ami-lib-gate.exe'
switch ($E2E) {
    'smoke' {
        Write-Host "[release] Running public synthetic host E2E smoke against $testBinary"
        $workRoot = Join-Path $resolvedDistDir ('.host-smoke-' + [Guid]::NewGuid().ToString('N'))
        New-Item -ItemType Directory -Path $workRoot | Out-Null
        try {
            & $smokeScript -PackageRoot $resolvedDistDir -WorkRoot $workRoot -ExecutablePath $testBinary
        } finally {
            Remove-Item -LiteralPath $workRoot -Recurse -Force
        }
    }
    'full' {
        Write-Host "[release] Running private full E2E from $e2eRoot against $testBinary"
        Push-Location -LiteralPath $e2eRoot
        try {
            & $e2ePython -m pytest -q tests_e2e/tests --ami-lib-gate-mode all `
                --ami-lib-gate-bin $testBinary --ami-lib-gate-cpu 68000 --ami-lib-gate-mem 16 `
                --ami-lib-gate-perf-baseline-mode measure --ami-lib-gate-perf-profile-suffix release
            if ($LASTEXITCODE -ne 0) {
                throw "Full E2E failed with exit code $LASTEXITCODE. Release aborted."
            }
        } finally {
            Pop-Location
        }
    }
    'none' { Write-Host '[release] Skipping host E2E tests (none selected)' }
}

$distDocs = Join-Path $resolvedDistDir 'docs'
New-Item -ItemType Directory -Path $distDocs -Force | Out-Null

$releaseNotes = @(
    "# AmiLibGate v$releaseVersion",
    '',
    'Windows executables built with Clang/llvm-mingw: UCRT for Win64, MSVCRT for Win32. Recommended: ami-lib-gate.exe (x64, SSE2 baseline; Windows 10 or later).',
    'ami-lib-gate-win32.exe: x86 with SSE2; ami-lib-gate-sse42.exe: x86-64-v2; ami-lib-gate-avx2.exe: x86-64-v3.',
    'Optional -upx executables are compressed copies of the corresponding variants.',
    '',
    'Amiga libraries and data files are not included. Obtain them separately; see [README.md](../README.md).',
    'Keep assigns.ini next to the executable and configure its paths for your installation.'
)
$releaseNotes | Set-Content -LiteralPath (Join-Path $distDocs 'RELEASES.md') -Encoding ascii
$packages = @(& (Join-Path $repoRoot 'scripts\package-release.ps1') `
    -SourcePath $resolvedDistDir -ManifestPath $manifestPath -BuildNumber $releaseMetadata.BuildNumber -IncludeUpx:($Upx -eq 'yes'))
if ($RunReleaseTests) {
    $baselineName = "ami-lib-gate-$($releaseMetadata.BuildNumber).zip"
    $baselinePackage = @($packages | Where-Object Name -eq $baselineName)
    if ($baselinePackage.Count -ne 1) {
        throw "Expected a freshly packaged baseline x64 ZIP named $baselineName."
    }
    & (Join-Path $repoRoot 'scripts\invoke-sandbox-smoke.ps1') `
        -PackagePath $baselinePackage[0].FullName `
        -TestScript (Join-Path $repoRoot 'scripts\test-sandbox-release.ps1')
}
Get-ReleaseChecksums -Directory $resolvedDistDir |
Set-Content -LiteralPath (Join-Path $resolvedDistDir 'SHA256SUMS.txt') -Encoding ascii

Write-Host ""
Write-Host "[release] All variants built in: $resolvedDistDir"
Get-ChildItem -LiteralPath $resolvedDistDir -Filter '*.exe' |
Sort-Object Name |
Select-Object Name, @{ Name = 'KB'; Expression = { [math]::Round($_.Length / 1KB, 1) } } |
Format-Table -AutoSize |
Out-Host
}