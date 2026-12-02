function Read-VersionMetadata {
  param([Parameter(Mandatory = $true)][string]$RepoRoot)

  $path = Join-Path $RepoRoot 'version.psd1'
  $data = Import-PowerShellDataFile -LiteralPath $path
  if ($data.Version -isnot [string] -or $data.Version -notmatch '^\d+\.\d+(?:\.\d+)?$') {
    throw "Invalid Version in $path; expected major.minor or major.minor.patch."
  }
  foreach ($part in $data.Version.Split('.')) {
    if ([long]::Parse($part) -gt 65535) { throw "Version component exceeds 65535 in $path." }
  }
  if ($data.BuildNumber -isnot [int] -or $data.BuildNumber -lt 0 -or $data.BuildNumber -gt 65535) {
    throw "Invalid BuildNumber in $path; expected an integer from 0 to 65535."
  }
  return $data
}

function Invoke-VersionedAction {
  param(
    [Parameter(Mandatory = $true)][string]$RepoRoot,
    [string[]]$GeneratedPaths = @(),
    [hashtable]$Metadata,
    [Parameter(Mandatory = $true)][Alias('Action')][scriptblock]$Operation
  )

  $lock = $null
  $originalFiles = @{}
  try {
    if (-not $Metadata) {
      $lock = [IO.FileStream]::new(
        (Join-Path $RepoRoot '.version.lock'), [IO.FileMode]::OpenOrCreate,
        [IO.FileAccess]::ReadWrite, [IO.FileShare]::None, 1, [IO.FileOptions]::DeleteOnClose
      )
    }
    $current = Read-VersionMetadata -RepoRoot $RepoRoot
    if ($Metadata) {
      if ($Metadata.Version -cne $current.Version -or $Metadata.BuildNumber -ne $current.BuildNumber -or
          $Metadata.BuildDate -notmatch '^\d{2}\.\d{2}\.\d{4}$') {
        throw 'Build metadata does not match the reserved release identity.'
      }
    }
    else {
      if ($current.BuildNumber -eq 65535) { throw 'BuildNumber exhausted the Windows version resource range.' }
      $Metadata = @{
        Version = $current.Version
        BuildNumber = $current.BuildNumber + 1
        BuildDate = Get-Date -Format 'dd.MM.yyyy'
      }
    }

    $paths = @($GeneratedPaths)
    if ($lock) { $paths += 'version.psd1' }
    foreach ($relativePath in $paths) {
      $path = Join-Path $RepoRoot $relativePath
      $originalFiles[$path] = if (Test-Path -LiteralPath $path) { [IO.File]::ReadAllBytes($path) } else { $null }
    }
    if ($lock) {
      $content = "@{`r`n  Version = '$($Metadata.Version)'`r`n  BuildNumber = $($Metadata.BuildNumber)`r`n}`r`n"
      [IO.File]::WriteAllText((Join-Path $RepoRoot 'version.psd1'), $content, [Text.Encoding]::ASCII)
    }
    Write-Host "[version] $($Metadata.Version) build $($Metadata.BuildNumber) ($($Metadata.BuildDate))"
    & $Operation $Metadata
  }
  catch {
    foreach ($path in $originalFiles.Keys) {
      if ($null -eq $originalFiles[$path]) {
        if (Test-Path -LiteralPath $path) { Remove-Item -LiteralPath $path -Force }
      }
      else { [IO.File]::WriteAllBytes($path, $originalFiles[$path]) }
    }
    throw
  }
  finally {
    if ($lock) { $lock.Dispose() }
  }
}

function Write-VersionHeader {
  param(
    [Parameter(Mandatory = $true)][string]$Path,
    [Parameter(Mandatory = $true)][hashtable]$Metadata,
    [Parameter(Mandatory = $true)][string]$Prefix
  )

  $parts = $Metadata.Version.Split('.')
  $patch = if ($parts.Length -eq 3) { $parts[2] } else { '0' }
  $header = @"
#ifndef ${Prefix}_VERSION_H
#define ${Prefix}_VERSION_H

#define ${Prefix}_VERSION_MAJOR $($parts[0])
#define ${Prefix}_VERSION_MINOR $($parts[1])
#define ${Prefix}_VERSION_PATCH $patch
#define ${Prefix}_VERSION_STRING "$($Metadata.Version)"
#define ${Prefix}_BUILD_NUMBER $($Metadata.BuildNumber)
#define ${Prefix}_BUILD_STRING "$($Metadata.BuildNumber)"
#define ${Prefix}_RELEASE_DATE_STRING "$($Metadata.BuildDate)"

#endif
"@
  [IO.File]::WriteAllText($Path, $header + "`r`n", [Text.Encoding]::ASCII)
}

function Set-VersionResource {
  param(
    [Parameter(Mandatory = $true)][string]$RepoRoot,
    [Parameter(Mandatory = $true)][string]$ExePath,
    [Parameter(Mandatory = $true)][hashtable]$Metadata,
    [hashtable]$Strings = @{},
    [string]$IconPath = (Join-Path $RepoRoot 'resources\icon.ico')
  )

  $resolved = (Resolve-Path -LiteralPath $ExePath -ErrorAction Stop).ProviderPath
  $icon = (Resolve-Path -LiteralPath $IconPath -ErrorAction Stop).ProviderPath
  if (-not ('Pafpg.Build.WindowsResources' -as [type])) {
    Add-Type -Path (Join-Path $RepoRoot 'scripts\windows-resources.cs') -ErrorAction Stop
  }
  $info = [Diagnostics.FileVersionInfo]::GetVersionInfo($resolved)
  $values = @{}
  foreach ($name in @('Comments', 'CompanyName', 'FileDescription', 'InternalName',
      'LegalCopyright', 'LegalTrademarks', 'OriginalFilename', 'PrivateBuild',
      'ProductName', 'SpecialBuild')) {
    if (-not [string]::IsNullOrEmpty($info.$name)) { $values[$name] = $info.$name }
  }
  foreach ($name in $Strings.Keys) { $values[$name] = $Strings[$name] }
  $values.FileVersion = "$($Metadata.Version) build $($Metadata.BuildNumber)"
  $values.ProductVersion = $values.FileVersion
  $temporary = Join-Path (Split-Path -Parent $resolved) ('.resources-' + [guid]::NewGuid().ToString('N') + '.exe')
  try {
    [IO.File]::Copy($resolved, $temporary)
    [Pafpg.Build.WindowsResources]::Write($temporary, $icon, $Metadata.Version, $Metadata.BuildNumber, $values)
    [IO.File]::Replace($temporary, $resolved, [System.Management.Automation.Language.NullString]::Value)
  } finally {
    if (Test-Path -LiteralPath $temporary) { Remove-Item -LiteralPath $temporary -Force }
  }
}

function Assert-VersionIdentity {
  param(
    [Parameter(Mandatory = $true)][string]$ExePath,
    [Parameter(Mandatory = $true)][hashtable]$Metadata,
    [string[]]$Arguments = @('--version'),
    [int]$ExpectedExitCode = 0
  )

  $output = (& $ExePath @Arguments 2>&1 | Out-String)
  $expected = [regex]::Escape("v$($Metadata.Version) build $($Metadata.BuildNumber)") + '(?!\d)'
  if ($LASTEXITCODE -ne $ExpectedExitCode -or $output -notmatch $expected) {
    throw "Executable does not report the reserved version: $ExePath`n$output"
  }
  $parts = $Metadata.Version.Split('.')
  if ($parts.Length -eq 2) { $parts += '0' }
  $expectedResource = ($parts -join '.') + ".$($Metadata.BuildNumber)"
  $info = [Diagnostics.FileVersionInfo]::GetVersionInfo($ExePath)
  foreach ($kind in @('File', 'Product')) {
    $actual = '{0}.{1}.{2}.{3}' -f $info."${kind}MajorPart", $info."${kind}MinorPart", $info."${kind}BuildPart", $info."${kind}PrivatePart"
    if ($actual -ne $expectedResource) {
      throw "Incorrect $kind version resource in ${ExePath}: $actual != $expectedResource"
    }
  }
}
