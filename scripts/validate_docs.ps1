param(
    [string]$Root = (Split-Path $PSScriptRoot -Parent)
)

$ErrorActionPreference = 'Stop'
$Root = (Resolve-Path -LiteralPath $Root).Path
$documents = @(Get-ChildItem -LiteralPath (Join-Path $Root 'docs') -Filter '*.md' -File -Recurse)
$documents += Get-Item -LiteralPath (Join-Path $Root 'README.md')

foreach ($document in Get-ChildItem -LiteralPath $Root -Filter '*.md' -File) {
    if ($document.Name -cnotin @('README.md', 'AGENTS.md')) {
        throw "Document belongs in docs/: $($document.FullName)"
    }
}

foreach ($document in $documents) {
    if ($document.Name -cnotmatch '^[A-Z0-9]+(?:-[A-Z0-9]+)*\.md$') {
        throw "Document filename must use UPPER-KEBAB-CASE.md: $($document.FullName)"
    }
    $content = Get-Content -LiteralPath $document.FullName -Raw -Encoding UTF8
    foreach ($link in [regex]::Matches($content, '!?(?:\[[^\]]*\])\(([^\s)]+)(?:\s+"[^"]*")?\)')) {
        $target = $link.Groups[1].Value
        if ($target -match '^(?:[a-z][a-z0-9+.-]*:|#)') {
            continue
        }
        $relative = [System.Uri]::UnescapeDataString(($target -split '[#?]', 2)[0])
        $path = [System.IO.Path]::GetFullPath((Join-Path $document.DirectoryName $relative))
        if (-not (Test-Path -LiteralPath $path)) {
            throw "Broken link in $($document.Name): $target"
        }
        $cursor = $path
        while ($cursor -and $cursor -ine $Root) {
            $parent = Split-Path $cursor -Parent
            if (-not $parent) {
                break
            }
            $actualNames = @(Get-ChildItem -LiteralPath $parent -Force | Select-Object -ExpandProperty Name)
            if ($actualNames -cnotcontains (Split-Path $cursor -Leaf)) {
                throw "Incorrect link case in $($document.Name): $target"
            }
            $cursor = $parent
        }
    }
}

Write-Host "Documentation checks passed ($($documents.Count) documents)."