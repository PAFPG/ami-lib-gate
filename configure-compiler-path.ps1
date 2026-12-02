param(
  [Parameter(Mandatory = $true)]
  [ValidateSet('msvc', 'mingw-ucrt', 'mingw-msvcrt', 'tcc-x86', 'tcc-x64')]
  [string]$CompilerTarget,

  [Parameter(Mandatory = $true)]
  [string]$CompilerPath
)

$ErrorActionPreference = 'Stop'

if (-not (Test-Path -LiteralPath $CompilerPath -PathType Leaf)) {
  throw "Compiler executable not found: $CompilerPath"
}

$resolvedPath = (Resolve-Path -LiteralPath $CompilerPath).Path
$isTcc = $CompilerTarget.StartsWith('tcc-', [StringComparison]::OrdinalIgnoreCase)
$expectedExecutable = if ($isTcc) { 'tcc.exe' } else { 'clang.exe' }
if ([IO.Path]::GetFileName($resolvedPath) -ine $expectedExecutable) {
  throw "Expected a $expectedExecutable file, got: $resolvedPath"
}

if (-not $isTcc) {
  $tripleOutput = & $resolvedPath -print-target-triple
  if ($LASTEXITCODE -ne 0) {
    throw "Could not read the target triple from: $resolvedPath"
  }
  $targetTriple = ($tripleOutput | Select-Object -First 1).Trim()
  $expectedTarget = if ($CompilerTarget -eq 'msvc') { 'windows-msvc' } else { 'windows-gnu' }
  if (-not $targetTriple.EndsWith($expectedTarget, [StringComparison]::OrdinalIgnoreCase)) {
    throw "Target mismatch: $CompilerTarget requires $expectedTarget, but the compiler reports $targetTriple."
  }
}

$variable = switch ($CompilerTarget) {
  'msvc' { 'CLANG_MSVC' }
  'mingw-ucrt' { 'CLANG_MINGW_UCRT' }
  'mingw-msvcrt' { 'CLANG_MINGW_MSVCRT' }
  'tcc-x86' { 'TCC_x86' }
  'tcc-x64' { 'TCC_x64' }
}
[Environment]::SetEnvironmentVariable($variable, $resolvedPath, 'User')
Write-Host "[configure] $variable = $resolvedPath"
Write-Host '[configure] Build scripts read the saved user environment; restart VS Code to refresh other tools.'
