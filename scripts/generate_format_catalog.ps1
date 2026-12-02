param(
    [string]$Binary = 'ami-lib-gate.exe',
    [string]$AmigaDir = 'amiga',
    [string]$OutputPath = 'docs/SUPPORTED-FORMATS.md'
)

$ErrorActionPreference = 'Stop'
$repoRoot = Split-Path -Parent $PSScriptRoot
$binaryPath = if ([System.IO.Path]::IsPathRooted($Binary)) { $Binary } else { Join-Path $repoRoot $Binary }
$amigaPath = if ([System.IO.Path]::IsPathRooted($AmigaDir)) { $AmigaDir } else { Join-Path $repoRoot $AmigaDir }
$catalogPath = if ([System.IO.Path]::IsPathRooted($OutputPath)) { $OutputPath } else { Join-Path $repoRoot $OutputPath }

$lines = [System.Collections.Generic.List[string]]::new()
$lines.Add('# XPK, XFD and XAD Format Catalog')
$lines.Add('')
$lines.Add('Snapshot of entries reported by the installed Amiga libraries running in the')
$lines.Add('emulated 68k runtime. This is not a guarantee that every listed format or')
$lines.Add('operation works: recognition, extraction and packing depend on the input,')
$lines.Add('library version, installed plugins and implemented AmigaOS calls.')
$lines.Add('No guest binaries or sample data are included in this document.')
$lines.Add('')
$lines.Add('See [installation instructions](../README.md#install-amiga-libraries).')
$lines.Add('To list your own installation, run `ami-lib-gate xpk list`, `xfd list` or')
$lines.Add('`xad list` with `--amiga <directory>`. To regenerate this snapshot:')
$lines.Add('')
$lines.Add('```powershell')
$lines.Add('./scripts/generate_format_catalog.ps1 -Binary ./ami-lib-gate.exe -AmigaDir ./amiga')
$lines.Add('```')

foreach ($flow in @('xpk', 'xfd', 'xad')) {
    $output = @(& $binaryPath $flow list --amiga $amigaPath --no-color 2>&1)
    if ($LASTEXITCODE -ne 0) {
        throw "Failed to enumerate $flow formats: $($output -join [Environment]::NewLine)"
    }
    $version = [regex]::Match(($output -join "`n"), '(?m)^\s*(\w+master\s+\d+\.\d+)\b')
    $table = @($output | ForEach-Object { [string]$_ } | Where-Object { $_.StartsWith('|') })
    $entries = @($table | Where-Object {
            $name = $_.Split('|')[1].Trim()
            $name -and $name -notin @('Id', 'Name') -and $name -notmatch '^[-+]+$'
        })
    if (-not $version.Success -or $entries.Count -eq 0) {
        throw "No library version or format entries returned by $flow."
    }
    $lines.Add('')
    $lines.Add("## $($flow.ToUpperInvariant())")
    $lines.Add('')
    $lines.Add(('Library: `{0}`. Reported entries: **{1}**.' -f $version.Groups[1].Value, $entries.Count))
    $lines.Add('')
    switch ($flow) {
        'xpk' { $lines.Add('Method IDs and descriptions returned by XPK sublibraries. Not all methods support both packing and unpacking.') }
        'xfd' { $lines.Add('Each row is an XFD slave, not necessarily a unique format. Rec/Dec indicate recognition/decrunch support for buffers or segments; + means available, - means absent.') }
        'xad' { $lines.Add('Each row is an XAD client. Scope distinguishes internal/external clients; Class distinguishes file archives, disk archives and filesystems. Recog is the recognition probe size in bytes, not a support score.') }
    }
    $lines.Add('')
    $lines.Add('```text')
    foreach ($row in $table) {
        $lines.Add($row.TrimEnd())
    }
    $lines.Add('```')
}

[System.IO.File]::WriteAllLines($catalogPath, $lines, [System.Text.UTF8Encoding]::new($false))
Write-Host "[catalog] Written $catalogPath"