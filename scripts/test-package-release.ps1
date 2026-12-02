$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem

$packager = Join-Path $PSScriptRoot 'package-release.ps1'
$manifestPath = Join-Path $PSScriptRoot '..\release-packages.psd1'
$manifest = Import-PowerShellDataFile -LiteralPath $manifestPath
$testRoot = Join-Path ([IO.Path]::GetTempPath()) ('release-packages-' + [guid]::NewGuid().ToString('N'))
$source = Join-Path $testRoot 'dist with spaces [release]'
New-Item -ItemType Directory -Path $source -Force | Out-Null

function Assert-Equal {
    param($Actual, $Expected, [string]$Message)
    if ($Actual -cne $Expected) { throw "$Message`nExpected: $Expected`nActual: $Actual" }
}

function Assert-Fails {
    param([scriptblock]$Action, [string]$MessagePattern)
    try { & $Action | Out-Null }
    catch {
        if ($_.Exception.Message -notmatch $MessagePattern) { throw }
        return
    }
    throw "Expected failure matching: $MessagePattern"
}

function Write-TestFile {
    param([string]$RelativePath, [string]$Content)
    $path = Join-Path $source $RelativePath
    New-Item -ItemType Directory -Path (Split-Path -Parent $path) -Force | Out-Null
    [IO.File]::WriteAllText($path, $Content)
}

try {
    $commonFiles = @(
        foreach ($pattern in $manifest.Common) {
            if ($pattern -eq 'docs\*.md') { 'docs\guide.md'; 'docs\second.md' }
            else { $pattern }
        }
    )
    foreach ($name in $commonFiles) { Write-TestFile $name "asset: $name" }
    foreach ($package in $manifest.Packages) {
        foreach ($name in $package.Files) {
            if ($name -ne '{common}') { Write-TestFile $name "binary: $name" }
        }
    }
    Write-TestFile 'unlisted.exe' 'not distributed'
    Write-TestFile 'private\local.cache' 'not distributed'
    $archives = @(& $packager -SourcePath $source -BuildNumber 123 -ManifestPath $manifestPath)
    Assert-Equal $archives.Count 4 'Default release must contain four ZIPs'
    Assert-Equal (@(Get-ChildItem -LiteralPath $source -Filter '*upx.zip').Count) 0 'UPX must be opt-in'
    $archives = @(& $packager -SourcePath $source -BuildNumber 123 -ManifestPath $manifestPath -IncludeUpx)
    Assert-Equal $archives.Count 8 'UPX release must contain eight ZIPs'
    foreach ($package in $manifest.Packages) {
        $name = $package.Name.Replace('{build_number}', '123')
        $archive = [IO.Compression.ZipFile]::OpenRead((Join-Path $source $name))
        try {
            $expected = @($commonFiles) + @($package.Files | Where-Object { $_ -ne '{common}' })
            $expected = @($expected | ForEach-Object { $_.Replace('\', '/') } | Sort-Object)
            $actual = @($archive.Entries | ForEach-Object { $_.FullName } | Sort-Object)
            Assert-Equal ($actual -join '|') ($expected -join '|') "Incorrect ZIP contents: $name"
            foreach ($entry in $archive.Entries) {
                $reader = [IO.StreamReader]::new($entry.Open())
                try {
                    $original = [IO.File]::ReadAllText((Join-Path $source $entry.FullName.Replace('/', '\')))
                    Assert-Equal ($reader.ReadToEnd()) $original "Incorrect payload: $($entry.FullName)"
                }
                finally { $reader.Dispose() }
            }
        }
        finally { $archive.Dispose() }
    }

    $customManifest = Join-Path $testRoot 'custom.psd1'
    [IO.File]::WriteAllText($customManifest, @'
@{
    Common = @('extra-docs')
    Packages = @(
        @{ Name = 'custom-{build_number}.zip'; Files = @('{common}', 'extra-docs\*.md') }
    )
}
'@)
    Write-TestFile 'extra-docs\first.md' 'first'
    Write-TestFile 'extra-docs\nested\second.md' 'second'
    $custom = @(& $packager -SourcePath $source -BuildNumber 456 -ManifestPath $customManifest)
    $archive = [IO.Compression.ZipFile]::OpenRead($custom[0].FullName)
    try {
        Assert-Equal $archive.Entries.Count 2 'Directories must recurse and duplicate paths must be deduplicated'
        Assert-Equal (@($archive.Entries | Where-Object { $_.FullName -eq 'extra-docs/nested/second.md' }).Count) 1 'Nested path must be preserved'
    }
    finally { $archive.Dispose() }

    $missingFile = @($manifest.Packages[3].Files | Where-Object { $_ -ne '{common}' })[0]
    Remove-Item -LiteralPath (Join-Path $source $missingFile)
    Assert-Fails { & $packager -SourcePath $source -BuildNumber 999 -ManifestPath $manifestPath } 'No package files match'
    Assert-Equal (@(Get-ChildItem -LiteralPath $source -Filter '*999*.zip').Count) 0 'Missing input must fail before writing any ZIP'
    foreach ($invalid in @(
        "@{ Common = @('extra-docs'); Packages = @(@{ Name = '../escape.zip'; Files = @('{common}') }) }",
        "@{ Common = @('..\outside.txt'); Packages = @(@{ Name = 'escape.zip'; Files = @('{common}') }) }",
        "@{ Common = @('extra-docs'); Packages = @(@{ Name = 'empty.zip'; Files = @() }) }",
        "@{ Common = @('extra-docs'); Packages = @(@{ Name = 'same.zip'; Files = @('{common}') }, @{ Name = 'same.zip'; Files = @('{common}') }) }"
    )) {
        [IO.File]::WriteAllText($customManifest, $invalid)
        Assert-Fails { & $packager -SourcePath $source -BuildNumber 1 -ManifestPath $customManifest } 'Invalid or duplicate|outside SourcePath|no file patterns'
    }
    Assert-Equal (@(Get-ChildItem -LiteralPath $source -Filter '*.zip').Count) 9 'Failures must not leave temporary ZIPs'
    Write-Host 'All release packaging tests passed.'
}
finally {
    Remove-Item -LiteralPath $testRoot -Recurse -Force
}
