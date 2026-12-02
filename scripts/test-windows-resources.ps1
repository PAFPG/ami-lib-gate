param([string[]]$ExecutablePath)

$ErrorActionPreference = 'Stop'
$repoRoot = Split-Path -Parent $PSScriptRoot
. (Join-Path $PSScriptRoot 'version-common.ps1')

function Assert-Resource {
  param([bool]$Condition, [string]$Message)
  if (-not $Condition) { throw $Message }
}

function Assert-Bytes {
  param([byte[]]$Actual, [byte[]]$Expected, [string]$Message)
  Assert-Resource ([Convert]::ToBase64String($Actual) -ceq [Convert]::ToBase64String($Expected)) $Message
}

function Read-PeResources {
  param([string]$Path)
  $bytes = [IO.File]::ReadAllBytes($Path)
  $pe = [BitConverter]::ToInt32($bytes, 0x3C)
  $optional = $pe + 24
  $directory = $optional + 96
  if ([BitConverter]::ToUInt16($bytes, $optional) -eq 0x20B) { $directory = $optional + 112 }
  $resourceRva = [BitConverter]::ToUInt32($bytes, $directory + 16)
  $result = @{}
  if ($resourceRva -eq 0) { return $result }
  $sectionCount = [BitConverter]::ToUInt16($bytes, $pe + 6)
  $sections = $optional + [BitConverter]::ToUInt16($bytes, $pe + 20)
  function Resolve-Rva {
    param([uint32]$Rva)
    for ($s = 0; $s -lt $sectionCount; $s++) {
      $section = $sections + $s * 40
      $start = [BitConverter]::ToUInt32($bytes, $section + 12)
      $size = [Math]::Max([BitConverter]::ToUInt32($bytes, $section + 8), [BitConverter]::ToUInt32($bytes, $section + 16))
      if ($Rva -ge $start -and $Rva -lt $start + $size) {
        return [int]($Rva - $start + [BitConverter]::ToUInt32($bytes, $section + 20))
      }
    }
    throw "Resource RVA outside PE sections: $Rva"
  }
  $base = Resolve-Rva $resourceRva
  function Read-Directory {
    param([int]$Offset, [string]$Prefix)
    $count = [int][BitConverter]::ToUInt16($bytes, $base + $Offset + 12) +
      [int][BitConverter]::ToUInt16($bytes, $base + $Offset + 14)
    for ($i = 0; $i -lt $count; $i++) {
      $entry = $base + $Offset + 16 + $i * 8
      $name = [BitConverter]::ToUInt32($bytes, $entry)
      $next = [BitConverter]::ToUInt32($bytes, $entry + 4)
      if ($name -band 0x80000000L) {
        $text = $base + ($name -band 0x7FFFFFFF)
        $length = [BitConverter]::ToUInt16($bytes, $text)
        $key = 's:' + [Text.Encoding]::Unicode.GetString($bytes, $text + 2, $length * 2)
      } else { $key = "i:$name" }
      $key = $Prefix + $key
      if ($next -band 0x80000000L) {
        Read-Directory ($next -band 0x7FFFFFFF) ($key + '/')
      } else {
        $data = $base + $next
        $rva = [BitConverter]::ToUInt32($bytes, $data)
        $length = [BitConverter]::ToUInt32($bytes, $data + 4)
        $payload = New-Object byte[] $length
        [Array]::Copy($bytes, (Resolve-Rva $rva), $payload, 0, $length)
        $result.Add($key, $payload)
      }
    }
  }
  Read-Directory 0 ''
  return $result
}

function Assert-Icons {
  param([hashtable]$Resources, [byte[]]$Icon)
  $groups = @($Resources.Keys | Where-Object { $_ -like 'i:14/*' })
  Assert-Resource ($groups.Count -gt 0) 'No icon group found.'
  $count = [BitConverter]::ToUInt16($Icon, 4)
  foreach ($key in $groups) {
    $group = $Resources[$key]
    Assert-Resource ([BitConverter]::ToUInt16($group, 4) -eq $count) "Image count differs: $key"
    $language = ($key -split '/')[-1]
    for ($i = 0; $i -lt $count; $i++) {
      $entry = 6 + 16 * $i
      $groupEntry = 6 + 14 * $i
      Assert-Bytes $group[$groupEntry..($groupEntry + 11)] $Icon[$entry..($entry + 11)] "Icon directory differs: $key/$i"
      $length = [BitConverter]::ToUInt32($Icon, $entry + 8)
      $offset = [BitConverter]::ToUInt32($Icon, $entry + 12)
      $id = [BitConverter]::ToUInt16($group, $groupEntry + 12)
      $imageKey = "i:3/i:$id/$language"
      Assert-Resource ($Resources.ContainsKey($imageKey)) "Missing icon image: $imageKey"
      Assert-Bytes $Resources[$imageKey] $Icon[$offset..($offset + $length - 1)] "Icon image differs: $imageKey"
    }
  }
}

if (-not ('Pafpg.Build.ResourceTestFixture' -as [type])) {
  Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
namespace Pafpg.Build {
    public static class ResourceTestFixture {
        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        public static extern IntPtr BeginUpdateResourceW(string path, bool deleteExisting);
        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        public static extern bool UpdateResourceW(IntPtr update, IntPtr type, string name, ushort language, byte[] data, uint size);
        [DllImport("kernel32.dll", SetLastError = true)]
        public static extern bool EndUpdateResourceW(IntPtr update, bool discard);
    }
}
'@
}

if (-not $ExecutablePath) {
  $ExecutablePath = @(Get-ChildItem -LiteralPath (Join-Path $repoRoot 'dist') -Filter '*.exe' -File |
    Where-Object { $_.BaseName -notlike '*-upx' } | ForEach-Object { $_.FullName })
}
Assert-Resource ($ExecutablePath.Count -gt 0) 'Pass -ExecutablePath or build release executables in dist first.'
$temporary = Join-Path ([IO.Path]::GetTempPath()) ('pafpg-resources-' + [guid]::NewGuid().ToString('N') + ' [test]')
[void][IO.Directory]::CreateDirectory($temporary)
$iconPath = Join-Path $repoRoot 'resources\icon.ico'
$icon = [IO.File]::ReadAllBytes($iconPath)
$metadata = @{ Version = '65535.2.3'; BuildNumber = 65535 }
$description = 'Resource test ' + [char]0x0141 + [char]0x2605
try {
  foreach ($path in $ExecutablePath) {
    if (-not [IO.Path]::IsPathRooted($path)) { $path = Join-Path $repoRoot $path }
    $target = Join-Path $temporary ([IO.Path]::GetFileName($path))
    [IO.File]::Copy($path, $target, $true)
    $before = Read-PeResources $target
    Assert-Icons $before $icon
    $beforeInfo = [Diagnostics.FileVersionInfo]::GetVersionInfo($target)
    Set-VersionResource -RepoRoot $repoRoot -ExePath $target -Metadata $metadata -Strings @{
      FileDescription = $description; FileVersion = 'must not override metadata'; ProductVersion = 'must not override metadata'
    }
    $after = Read-PeResources $target
    Assert-Icons $after $icon
    foreach ($key in $before.Keys) {
      if ($key -notmatch '^i:(3|14|16)/') {
        Assert-Resource ($after.ContainsKey($key)) "Unrelated resource removed: $key"
        Assert-Bytes $after[$key] $before[$key] "Unrelated resource changed: $key"
      }
      if ($key -like 'i:14/*') { Assert-Resource ($after.ContainsKey($key)) "Icon name/language changed: $key" }
    }
    $info = [Diagnostics.FileVersionInfo]::GetVersionInfo($target)
    Assert-Resource ($info.FileVersion -ceq '65535.2.3 build 65535') 'Wrong FileVersion string.'
    Assert-Resource ($info.ProductVersion -ceq $info.FileVersion) 'Wrong ProductVersion string.'
    Assert-Resource ($info.FileDescription -ceq $description) 'Unicode metadata was not preserved.'
    foreach ($prefix in 'File', 'Product') {
      $parts = @($info."${prefix}MajorPart", $info."${prefix}MinorPart", $info."${prefix}BuildPart", $info."${prefix}PrivatePart")
      Assert-Resource (($parts -join '.') -ceq '65535.2.3.65535') "Wrong numeric $prefix version."
    }
    foreach ($property in 'CompanyName', 'ProductName', 'InternalName', 'OriginalFilename',
        'LegalCopyright', 'LegalTrademarks', 'Comments', 'PrivateBuild', 'SpecialBuild') {
      Assert-Resource ([string]$info.$property -ceq [string]$beforeInfo.$property) "Metadata lost: $property"
    }

    $groupKey = @($after.Keys | Where-Object { $_ -like 'i:14/*' })[0]
    $group = $after[$groupKey]
    $extra = [Text.Encoding]::UTF8.GetBytes('Unrelated resource regression')
    $update = [Pafpg.Build.ResourceTestFixture]::BeginUpdateResourceW($target, $false)
    Assert-Resource ($update -ne [IntPtr]::Zero) 'Fixture transaction could not start.'
    $commit = $false
    try {
      Assert-Resource ([Pafpg.Build.ResourceTestFixture]::UpdateResourceW($update, [IntPtr]10, 'PAFPG_TEST_DATA', 1033, $extra, $extra.Length)) 'Cannot add fixture RCDATA.'
      Assert-Resource ([Pafpg.Build.ResourceTestFixture]::UpdateResourceW($update, [IntPtr]14, 'PAFPG_TEST_ICON', 1045, $group, $group.Length)) 'Cannot add named Polish icon fixture.'
      $commit = $true
    } finally {
      Assert-Resource ([Pafpg.Build.ResourceTestFixture]::EndUpdateResourceW($update, -not $commit)) 'Fixture transaction could not finish.'
    }
    $fixture = Read-PeResources $target
    Set-VersionResource -RepoRoot $repoRoot -ExePath $target -Metadata $metadata
    $again = Read-PeResources $target
    Assert-Icons $again $icon
    Assert-Bytes $again['i:10/s:PAFPG_TEST_DATA/i:1033'] $extra 'RCDATA payload changed.'
    Assert-Resource ($again.ContainsKey('i:14/s:PAFPG_TEST_ICON/i:1045')) 'Named/localized icon group removed.'
    Assert-Resource (@($again.Keys | Where-Object { $_ -like 'i:14/*' }).Count -eq
      @($fixture.Keys | Where-Object { $_ -like 'i:14/*' }).Count) 'Duplicate icon groups added.'
    Set-VersionResource -RepoRoot $repoRoot -ExePath $target -Metadata $metadata
    $repeated = Read-PeResources $target
    Assert-Resource ($repeated.Count -eq $again.Count) 'Repeated updates added resources.'
    foreach ($key in $again.Keys) { Assert-Bytes $repeated[$key] $again[$key] "Repeated update changed $key" }

    $hash = (Get-FileHash -LiteralPath $target -Algorithm SHA256).Hash
    $invalidIcon = Join-Path $temporary 'invalid.ico'
    $badOffset = [byte[]]$icon.Clone()
    [Array]::Copy([BitConverter]::GetBytes([uint32]::MaxValue), 0, $badOffset, 18, 4)
    foreach ($badIcon in @([byte[]]@(), [byte[]]@(0, 0, 1, 0, 1, 0), $badOffset)) {
      [IO.File]::WriteAllBytes($invalidIcon, $badIcon)
      $failed = $false
      try { Set-VersionResource -RepoRoot $repoRoot -ExePath $target -Metadata $metadata -IconPath $invalidIcon }
      catch [Management.Automation.MethodInvocationException] { $failed = $true }
      Assert-Resource $failed 'Invalid ICO was accepted.'
      Assert-Resource ((Get-FileHash -LiteralPath $target -Algorithm SHA256).Hash -ceq $hash) 'Failed update changed the executable.'
    }
    Assert-Resource (@(Get-ChildItem -LiteralPath $temporary -Filter '.resources-*' -Force).Count -eq 0) 'Temporary resource output leaked.'
    Write-Host "PASS: $path (icons, versions, Unicode, named/localized groups, RCDATA, repeatability, rollback)"
  }
} finally {
  Remove-Item -LiteralPath $temporary -Recurse -Force
}
