[CmdletBinding()]
param(
  [string]$SourcePath = (Join-Path $PSScriptRoot '..\dist'),
  [string]$ManifestPath = (Join-Path $PSScriptRoot '..\release-packages.psd1'),
  [Parameter(Mandatory = $true)]
  [ValidatePattern('^\d+$')]
  [string]$BuildNumber,
  [switch]$IncludeUpx
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
$sourceRoot = (Get-Item -LiteralPath $SourcePath).FullName.TrimEnd('\') + '\'
$manifest = Import-PowerShellDataFile -LiteralPath $ManifestPath
if (-not $manifest.Common -or -not $manifest.Packages) {
  throw 'The manifest must contain Common and Packages lists.'
}
$directories = @()
if ($manifest.ContainsKey('Directories')) {
  foreach ($directory in $manifest.Directories) {
    if ($directory -notmatch '^[\w-]+(?:/[\w-]+)*$') {
      throw "Invalid package directory: $directory"
    }
    $directories += "$directory/"
  }
}

function Resolve-PackageFiles {
  param([string[]]$Patterns)

  foreach ($pattern in $Patterns) {
    if ([System.IO.Path]::IsPathRooted($pattern)) {
      throw "Package paths must be relative: $pattern"
    }
    if ($pattern -split '[\\/]' -contains '..') {
      throw "Package path is outside SourcePath: $pattern"
    }
    $fullPattern = Join-Path ([System.Management.Automation.WildcardPattern]::Escape($sourceRoot)) $pattern
    if (-not (Test-Path -Path $fullPattern)) {
      throw "No package files match: $pattern"
    }
    $matches = @(Get-Item -Path $fullPattern -Force)
    if ($matches.Count -eq 0) {
      throw "No package files match: $pattern"
    }
    foreach ($match in $matches) {
      if ($match.PSIsContainer) {
        Get-ChildItem -LiteralPath $match.FullName -Recurse -File -Force
      }
      else {
        $match
      }
    }
  }
}

# Resolve every package before writing any archive, so missing inputs fail early.
$packages = @()
$names = @{}
foreach ($package in $manifest.Packages) {
  if ($package.ContainsKey('Upx') -and $package.Upx -and -not $IncludeUpx) {
    continue
  }
  $name = $package.Name.Replace('{build_number}', $BuildNumber)
  if ($name -notmatch '^[^\\/:*?"<>|{}]+\.zip$' -or $names.ContainsKey($name)) {
    throw "Invalid or duplicate package name: $name"
  }
  $names[$name] = $true
  $patterns = @(
    foreach ($pattern in $package.Files) {
      if ($pattern -eq '{common}') { $manifest.Common }
      else { $pattern }
    }
  )
  if ($patterns.Count -eq 0) {
    throw "Package has no file patterns: $name"
  }
  $files = @(Resolve-PackageFiles -Patterns $patterns | Sort-Object FullName -Unique)
  if ($files.Count -eq 0) {
    throw "Package has no files: $name"
  }
  $packages += @{ Name = $name; Files = $files }
}
if ($packages.Count -eq 0) {
  throw 'The manifest selected no packages.'
}

foreach ($package in $packages) {
  $destination = Join-Path $sourceRoot $package.Name
  $temporaryPath = Join-Path $sourceRoot ([guid]::NewGuid().ToString('N') + '.zip')
  try {
    $archive = [System.IO.Compression.ZipFile]::Open($temporaryPath, [System.IO.Compression.ZipArchiveMode]::Create)
    try {
      foreach ($directory in $directories) {
        [void]$archive.CreateEntry($directory)
      }
      foreach ($file in $package.Files) {
        $entryName = $file.FullName.Substring($sourceRoot.Length).Replace('\', '/')
        if ($entryName -notlike '*/*' -and $file.Extension -match '^\.(md|avif|bmp|gif|ico|jpe?g|png|svg|tiff?|webp)$') {
          $entryName = "docs/$entryName"
        }
        [System.IO.Compression.ZipFileExtensions]::CreateEntryFromFile(
          $archive, $file.FullName, $entryName, [System.IO.Compression.CompressionLevel]::Optimal
        ) | Out-Null
      }
    }
    finally {
      $archive.Dispose()
    }
    Move-Item -LiteralPath $temporaryPath -Destination $destination -Force
    Write-Host "[package] ZIP -> $destination"
    Get-Item -LiteralPath $destination
  }
  finally {
    if (Test-Path -LiteralPath $temporaryPath) {
      Remove-Item -LiteralPath $temporaryPath -Force
    }
  }
}
