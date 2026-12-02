$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
. (Join-Path $PSScriptRoot 'version-common.ps1')

$root = Join-Path ([IO.Path]::GetTempPath()) ('version-test-' + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $root | Out-Null
$versionPath = Join-Path $root 'version.psd1'
$headerPath = Join-Path $root 'generated.h'

function Assert-Equal {
  param($Actual, $Expected)
  if ($Actual -cne $Expected) { throw "Expected '$Expected', got '$Actual'." }
}

function Assert-Fails {
  param([scriptblock]$Operation, [string]$Pattern)
  try { & $Operation | Out-Null }
  catch {
    if ($_.Exception.Message -notmatch $Pattern) { throw }
    return
  }
  throw "Expected failure matching $Pattern."
}

function Reset-Version {
  param([string]$Version = '2.3.4', [string]$BuildNumber = '10')
  [IO.File]::WriteAllText($versionPath, "@{ Version = '$Version'; BuildNumber = $BuildNumber }")
}

try {
  Reset-Version
  Invoke-VersionedAction -RepoRoot $root -GeneratedPaths 'generated.h' -Action {
    param($metadata)
    Assert-Equal $metadata.BuildNumber 11
    Write-VersionHeader -Path $headerPath -Metadata $metadata -Prefix 'TEST'
  }
  Assert-Equal (Read-VersionMetadata $root).BuildNumber 11
  if ([IO.File]::ReadAllText($headerPath) -notmatch '#define TEST_BUILD_NUMBER 11') {
    throw 'Generated header is missing its build number.'
  }
  Invoke-VersionedAction -RepoRoot $root -Action {
    param($release)
    Assert-Equal $release.BuildNumber 12
    for ($variant = 0; $variant -lt 5; $variant++) {
      Invoke-VersionedAction -RepoRoot $root -GeneratedPaths 'generated.h' -Metadata $release -Action {
        param($build)
        Assert-Equal $build.BuildNumber 12
        Assert-Equal $build.Version '2.3.4'
        Write-VersionHeader -Path $headerPath -Metadata $build -Prefix 'TEST'
      }
    }
    $blocked = $false
    try { Invoke-VersionedAction -RepoRoot $root -Action { throw 'Must not run' } }
    catch {
      if ($_.Exception.GetBaseException() -isnot [IO.IOException]) { throw }
      $blocked = $true
    }
    Assert-Equal $blocked $true
  }
  Assert-Equal (Read-VersionMetadata $root).BuildNumber 12
  $versionBefore = [Convert]::ToBase64String([IO.File]::ReadAllBytes($versionPath))
  $headerBefore = [Convert]::ToBase64String([IO.File]::ReadAllBytes($headerPath))
  Assert-Fails {
    Invoke-VersionedAction -RepoRoot $root -GeneratedPaths @('generated.h', 'new.h') -Action {
      param($metadata)
      Invoke-VersionedAction -RepoRoot $root -GeneratedPaths 'generated.h' -Metadata $metadata -Action {
        param($build)
        Write-VersionHeader -Path $headerPath -Metadata $build -Prefix 'TEST'
      }
      [IO.File]::WriteAllText((Join-Path $root 'new.h'), 'temporary')
      throw 'Simulated packaging failure'
    }
  } 'Simulated packaging failure'
  Assert-Equal ([Convert]::ToBase64String([IO.File]::ReadAllBytes($versionPath))) $versionBefore
  Assert-Equal ([Convert]::ToBase64String([IO.File]::ReadAllBytes($headerPath))) $headerBefore
  Assert-Equal (Test-Path -LiteralPath (Join-Path $root 'new.h')) $false
  Assert-Equal (Test-Path -LiteralPath (Join-Path $root '.version.lock')) $false

  Assert-Fails {
    Invoke-VersionedAction -RepoRoot $root -Metadata @{Version='2.3.4'; BuildNumber=99; BuildDate='01.01.2026'} -Action { throw 'Must not run' }
  } 'reserved release identity'
  foreach ($value in @('-1', '65536', "'12'", '1.5')) {
    Reset-Version -BuildNumber $value
    Assert-Fails { Invoke-VersionedAction -RepoRoot $root -Action { throw 'Must not run' } } 'Invalid BuildNumber'
  }
  foreach ($value in @('bad', '1', '1.2.3.4', '65536.0')) {
    Reset-Version -Version $value
    Assert-Fails { Invoke-VersionedAction -RepoRoot $root -Action { throw 'Must not run' } } 'Invalid Version|exceeds 65535'
  }
  Reset-Version -BuildNumber '65535'
  Assert-Fails { Invoke-VersionedAction -RepoRoot $root -Action { throw 'Must not run' } } 'exhausted'
  Reset-Version -Version '1.7' -BuildNumber '65534'
  Invoke-VersionedAction -RepoRoot $root -Action {
    param($metadata)
    Write-VersionHeader -Path $headerPath -Metadata $metadata -Prefix 'TEST'
    Assert-Equal $metadata.BuildNumber 65535
  }
  if ([IO.File]::ReadAllText($headerPath) -notmatch '#define TEST_VERSION_PATCH 0') {
    throw 'Two-component versions must generate a zero patch component.'
  }
  Write-Host 'All shared version tests passed.'
}
finally {
  Remove-Item -LiteralPath $root -Recurse -Force
}
