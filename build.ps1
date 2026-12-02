param(
  [ValidateSet('dev', 'release', 'memwatch', 'unit', 'asan')]
  [string]$BuildType = 'dev',

  [ValidateSet('TCC', 'clang')]
  [string]$Compiler = 'TCC',

  [ValidateSet('win32', 'win64')]
  [string]$Arch = 'win64',

  [ValidateSet('native', 'sse2', 'sse42', 'avx2')]
  [string]$Optimization = 'native',

  [ValidateSet('msvc', 'mingw-ucrt', 'mingw-msvcrt')]
  [string]$Toolchain = 'mingw-ucrt',

  [ValidateSet('static', 'dynamic')]
  [string]$MsvcRuntime = 'static',

  [ValidateSet('no', 'yes')]
  [string]$Upx = 'no',

  [string]$OutputPath,
  [hashtable]$VersionMetadata
)

$ErrorActionPreference = 'Stop'

$repoRoot = $PSScriptRoot
Set-Location $repoRoot

$versionHeader = Join-Path $repoRoot 'include\ami_lib_gate_version.h'
$tmpDir = Join-Path $repoRoot 'scripts\tmp'
$memwatchDir = Join-Path $repoRoot 'build\memwatch'

$sourceFiles = @(
  'src\flows\main.c',
  'src\flows\flow_xvs.c',
  'src\flows\flow_xfd.c',
  'src\flows\flow_xad.c',
  'src\flows\flow_xpk.c',
  'src\flows\flow_fileid.c',
  'src\flows\flow_id.c',
  'src\flows\flow_idm.c',
  'src\flows\flow_exe.c',
  'src\hunk_analysis.c',
  'src\flows\flow_path_utils.c',
  'src\flows\flow_parallel_utils.c',
  'src\flows\flow_archive_scan_utils.c',
  'src\flows\flow_output_utils.c',
  'src\flows\flow_library_summary.c',
  'src\flows\flow_helper_stdio.c',
  'src\trace_utils.c',
  'src\config.c',
  'src\68k\m68k_mem_utils.c',
  'src\68k\musashi_core.c',
  'src\68k\mem.c',
  'src\bridges\trap_dispatch.c',
  'src\bridges\trap_dispatch_common.c',
  'src\bridges\trap_vector_dispatch.c',
  'src\bridges\trap_svc_dispatch.c',
  'src\bridges\trap_lib_exec.c',
  'src\bridges\trap_lib_graphics.c',
  'src\bridges\trap_lib_timer.c',
  'src\bridges\trap_lib_locale.c',
  'src\bridges\trap_lib_intuition.c',
  'src\bridges\trap_lib_dos.c',
  'src\bridges\trap_lib_utility.c',
  'src\bridges\lvo_registry.c',
  'src\bridges\bridge_utils.c',
  'src\bridges\bridge_stack_utils.c',
  'src\bridges\shim_exec.c',
  'src\hunk_loader.c',
  'src\bridges\xvs_bridge.c',
  'src\bridges\xfd_bridge.c',
  'src\bridges\xad_bridge.c',
  'src\bridges\xpk_bridge.c',
  'src\bridges\fileid_bridge.c',
  'src\bridges\idm_bridge.c',
  'src\adf_io.c',
  'third_party\musashi\m68kcpu.c',
  'third_party\musashi\m68kops.c',
  'third_party\musashi\m68kdasm.c',
  'third_party\musashi\softfloat\softfloat.c'
)

function Invoke-ExternalCommand {
  param(
    [Parameter(Mandatory = $true)]
    [string]$FilePath,

    [string[]]$Arguments = @(),

    [Parameter(Mandatory = $true)]
    [string]$FailureMessage
  )

  & $FilePath @Arguments
  if ($LASTEXITCODE -ne 0) {
    throw $FailureMessage
  }
}

function Resolve-RepoPath {
  param([Parameter(Mandatory = $true)][string]$Path)

  if ([System.IO.Path]::IsPathRooted($Path)) {
    return $Path
  }

  return Join-Path $repoRoot $Path
}

function Resolve-OutputPath {
  if ($OutputPath) {
    return Resolve-RepoPath -Path $OutputPath
  }

  switch ($BuildType) {
    'dev' {
      return Join-Path $repoRoot 'ami-lib-gate.exe'
    }
    'memwatch' {
      return Join-Path $repoRoot 'dist\ami-lib-gate-memwatch.exe'
    }
    'asan' {
      return Join-Path $repoRoot 'dist\ami-lib-gate-asan.exe'
    }
    'unit' {
      return Join-Path $repoRoot ("build\unit\bridge-stack-tests-{0}.exe" -f $Compiler.ToLowerInvariant())
    }
    'release' {
      if ($Arch -eq 'win64' -and $Optimization -in @('native', 'sse2')) {
        return Join-Path $repoRoot 'ami-lib-gate-release.exe'
      }

      if ($Arch -eq 'win32' -and $Optimization -eq 'sse2') {
        return Join-Path $repoRoot 'dist\ami-lib-gate-win32.exe'
      }
      if ($Arch -eq 'win32') {
        return Join-Path $repoRoot ("dist\ami-lib-gate-win32-{0}.exe" -f $Optimization)
      }

      return Join-Path $repoRoot ("dist\ami-lib-gate-{0}.exe" -f $Optimization)
    }
  }
}

function Ensure-OutputDirectory {
  param([Parameter(Mandatory = $true)][string]$Path)

  $parent = Split-Path -Parent $Path
  if ($parent -and -not (Test-Path -LiteralPath $parent)) {
    New-Item -ItemType Directory -Path $parent -Force | Out-Null
  }
}

function Resolve-ConfiguredCommand {
  param(
    [Parameter(Mandatory = $true)][string]$EnvironmentVariable,
    [Parameter(Mandatory = $true)][string]$CommandName
  )

  $configuredPath = [Environment]::GetEnvironmentVariable($EnvironmentVariable, 'Process')
  if (-not $configuredPath) {
    $configuredPath = [Environment]::GetEnvironmentVariable($EnvironmentVariable, 'User')
  }
  if ($configuredPath) {
    $command = Get-Command $configuredPath -ErrorAction SilentlyContinue
    if (-not $command) {
      throw "$EnvironmentVariable points to an invalid compiler command: $configuredPath"
    }
    return $command.Source
  }
  $command = Get-Command $CommandName -ErrorAction SilentlyContinue
  if (-not $command) {
    throw "$CommandName not found. Set $EnvironmentVariable to the matching compiler executable."
  }
  return $command.Source
}

function Resolve-Tcc {
  $variable = if ($Arch -eq 'win32') { 'TCC_x86' } else { 'TCC_x64' }
  return Resolve-ConfiguredCommand -EnvironmentVariable $variable -CommandName 'tcc.exe'
}

function Resolve-Clang {
  $variable = switch ($Toolchain) {
    'msvc' { 'CLANG_MSVC' }
    'mingw-ucrt' { 'CLANG_MINGW_UCRT' }
    'mingw-msvcrt' { 'CLANG_MINGW_MSVCRT' }
  }
  if ($Toolchain -ne 'msvc' -and
    -not [Environment]::GetEnvironmentVariable($variable, 'Process') -and
    -not [Environment]::GetEnvironmentVariable($variable, 'User')) {
    throw "Set $variable to the matching llvm-mingw bin\clang.exe."
  }
  $path = Resolve-ConfiguredCommand -EnvironmentVariable $variable -CommandName 'clang.exe'
  $kind = Get-ClangToolchainKind -CompilerPath $path
  $expectedKind = if ($Toolchain -eq 'msvc') { 'windows-msvc' } else { 'windows-gnu' }
  if ($kind -ne $expectedKind) {
    throw "$variable resolves to $kind, but -Toolchain $Toolchain requires $expectedKind."
  }
  return $path
}

function Resolve-Python {
  $venvPython = Join-Path $repoRoot '.venv\Scripts\python.exe'
  if (Test-Path -LiteralPath $venvPython) {
    return $venvPython
  }

  $command = Get-Command 'python.exe' -ErrorAction SilentlyContinue
  if (-not $command) {
    throw 'Python not found. Install Python or create the repository .venv before building.'
  }

  return $command.Source
}

function Generate-LvoHeader {
  $pythonExe = Resolve-Python
  $generator = Join-Path $repoRoot 'scripts\generate_lvo_header.py'
  $registry = Join-Path $repoRoot 'resources\LVOs.i'
  $header = Join-Path $repoRoot 'include\lvo.h'

  Invoke-ExternalCommand -FilePath $pythonExe -Arguments @(
    $generator,
    '--input',
    $registry,
    '--output',
    $header
  ) -FailureMessage 'Failed to generate include\lvo.h from resources\LVOs.i.'
}

function Get-ClangTargetLine {
  param([Parameter(Mandatory = $true)][string]$CompilerPath)

  $clangVersion = & $CompilerPath --version
  if ($LASTEXITCODE -ne 0) {
    throw "Failed to query clang version from $CompilerPath."
  }

  return $clangVersion | Where-Object { $_ -like 'Target:*' } | Select-Object -First 1
}

function Get-ClangToolchainKind {
  param([Parameter(Mandatory = $true)][string]$CompilerPath)

  $targetLine = Get-ClangTargetLine -CompilerPath $CompilerPath
  if ($targetLine -match 'windows-msvc') {
    return 'windows-msvc'
  }

  if ($targetLine -match 'windows-gnu') {
    return 'windows-gnu'
  }

  throw "Unsupported clang target '$targetLine'. Expected a Windows clang toolchain."
}

function Ensure-MusashiTables {
  $opsPath = Join-Path $repoRoot 'third_party\musashi\m68kops.c'
  $opsHeaderPath = Join-Path $repoRoot 'third_party\musashi\m68kops.h'
  if ((Test-Path -LiteralPath $opsPath) -and (Test-Path -LiteralPath $opsHeaderPath)) {
    return
  }

  $tccExe = Resolve-Tcc
  $m68kmakeSource = Join-Path $repoRoot 'third_party\musashi\m68kmake.c'
  $m68kmakeExe = Join-Path $repoRoot 'third_party\musashi\m68kmake.exe'

  Write-Host '[build] Generating Musashi opcode tables...'
  Invoke-ExternalCommand -FilePath $tccExe -Arguments @($m68kmakeSource, '-o', $m68kmakeExe) -FailureMessage 'Failed to compile Musashi opcode generator.'

  Push-Location (Join-Path $repoRoot 'third_party\musashi')
  try {
    Invoke-ExternalCommand -FilePath '.\m68kmake.exe' -FailureMessage 'Failed to generate Musashi opcode tables.'
  } finally {
    Pop-Location
  }

  if (-not (Test-Path -LiteralPath $opsPath) -or -not (Test-Path -LiteralPath $opsHeaderPath)) {
    throw 'Missing Musashi opcode tables after generation.'
  }
}

function Invoke-WithVersionRollback {
  param(
    [Parameter(Mandatory = $true)]
    [scriptblock]$Action
  )

  . (Join-Path $repoRoot 'scripts\version-common.ps1')
  Invoke-VersionedAction -RepoRoot $repoRoot -GeneratedPaths 'include\ami_lib_gate_version.h' -Metadata $VersionMetadata -Action {
    param($metadata)
    Write-VersionHeader -Path $versionHeader -Metadata $metadata -Prefix 'AMI_LIB_GATE'
    & $Action
  }
}

function Get-ClangArchFlags {
  $cpu = if ($Arch -eq 'win32') { 'i686' } else { 'x86_64' }
  $abi = if ($Toolchain -eq 'msvc') { 'pc-windows-msvc' } else { 'w64-windows-gnu' }
  $flags = @("--target=$cpu-$abi")
  if ($Optimization -eq 'native') {
    return $flags + '-march=native'
  }
  if ($Arch -eq 'win64') {
    $march = switch ($Optimization) {
      'sse2' { 'x86-64' }
      'sse42' { 'x86-64-v2' }
      'avx2' { 'x86-64-v3' }
    }
    return $flags + @("-march=$march", '-mtune=generic')
  }

  switch ($Optimization) {
    'sse2' { return $flags + @('-march=pentium4', '-msse2', '-mfpmath=sse', '-mtune=generic') }
    'sse42' { return $flags + @('-march=nehalem', '-mfpmath=sse', '-mtune=generic') }
    'avx2' { return $flags + @('-march=haswell', '-mfpmath=sse', '-mtune=generic') }
  }
}

function Get-BuildProfileDefines {
  $buildFlavorDefine = switch ($BuildType) {
    'dev' { '-DAMI_LIB_GATE_BUILD_FLAVOR_DEBUG' }
    'memwatch' { '-DAMI_LIB_GATE_BUILD_FLAVOR_DEBUG' }
    'unit' { '-DAMI_LIB_GATE_BUILD_FLAVOR_DEBUG' }
    'asan' { '-DAMI_LIB_GATE_BUILD_FLAVOR_DEBUG' }
    'release' { '-DAMI_LIB_GATE_BUILD_FLAVOR_RELEASE' }
  }
  $architectureDefine = switch ($Arch) {
    'win32' { '-DAMI_LIB_GATE_BUILD_ARCH_X86' }
    'win64' { '-DAMI_LIB_GATE_BUILD_ARCH_X64' }
  }
  $optimizationDefine = switch ($Optimization) {
    'native' { '-DAMI_LIB_GATE_BUILD_OPT_NATIVE' }
    'sse2' { '-DAMI_LIB_GATE_BUILD_OPT_SSE2' }
    'sse42' { '-DAMI_LIB_GATE_BUILD_OPT_SSE42' }
    'avx2' { '-DAMI_LIB_GATE_BUILD_OPT_AVX2' }
  }

  return @($buildFlavorDefine, $architectureDefine, $optimizationDefine)
}

function Get-ClangLinkFlags {
  if ($Toolchain -eq 'msvc') {
    return @('-Wl,/OPT:REF', '-Wl,/OPT:ICF')
  }

  return @('-Wl,--gc-sections')
}

function Get-CompilerFlags {
  $flags = @('-std=c99', '-D_CRT_SECURE_NO_WARNINGS')
  if ($Compiler -eq 'TCC') {
    $flags += $(if ($Arch -eq 'win32') { '-m32' } else { '-m64' })
  } else {
    $flags += (Get-ClangArchFlags) + '-fuse-ld=lld'
    if ($Toolchain -eq 'msvc') {
      $runtime = if ($MsvcRuntime -eq 'dynamic') { 'dll' } else { 'static' }
      $flags += "-fms-runtime-lib=$runtime"
    }
  }
  switch ($BuildType) {
    'release' {
      if ($Compiler -eq 'clang') {
        $flags += @('-O3', '-flto', '-ffunction-sections', '-fdata-sections') + (Get-ClangLinkFlags)
      } else {
        $flags += '-O2'
      }
    }
    'memwatch' { $flags += @('-O0', '-g', '-DMEMWATCH', '-DMEMWATCH_STDIO') }
    'asan' { $flags += @('-O1', '-g', '-fsanitize=address', '-fno-omit-frame-pointer') }
    default { $flags += @('-O2', '-g') }
  }
  return $flags
}

function New-ReleaseResourceObject {
  param([Parameter(Mandatory = $true)][string]$OriginalFilename)

  $rcVersionInc = Join-Path $tmpDir 'ami_lib_gate_release_version.rcinc'
  $iconRc = Join-Path $repoRoot 'resources\ami_lib_gate_release.rc'
  $llvmResObject = Join-Path $tmpDir 'ami-lib-gate-release-icon.res'

  & (Join-Path $repoRoot 'scripts\generate_release_rc_version.ps1') -HeaderPath $versionHeader -OutputPath $rcVersionInc -OriginalFilename $OriginalFilename

  if (-not (Test-Path -LiteralPath (Join-Path $repoRoot 'resources\icon.ico'))) {
    throw 'Missing icon.ico required by release icon resource.'
  }

  Remove-Item -LiteralPath $llvmResObject -Force -ErrorAction SilentlyContinue

  $llvmRcPath = Join-Path (Split-Path -Parent $compilerExe) 'llvm-rc.exe'
  $llvmRc = Get-Command $llvmRcPath -ErrorAction SilentlyContinue
  if (-not $llvmRc) {
    $llvmRc = Get-Command 'llvm-rc.exe' -ErrorAction SilentlyContinue
  }
  if ($llvmRc) {
    Invoke-ExternalCommand -FilePath $llvmRc.Source -Arguments @('/I', $tmpDir, '/fo', $llvmResObject, $iconRc) -FailureMessage 'llvm-rc failed to compile release resources.'
    return $llvmResObject
  }

  throw 'Missing llvm-rc, cannot embed release icon.'
}

function Remove-ReleaseTempFiles {
  Remove-Item -LiteralPath (Join-Path $tmpDir 'ami-lib-gate-release-icon.res') -Force -ErrorAction SilentlyContinue
  Remove-Item -LiteralPath (Join-Path $tmpDir 'ami_lib_gate_release_version.rcinc') -Force -ErrorAction SilentlyContinue
}

function Set-TccReleaseResources {
  param([Parameter(Mandatory = $true)][string]$ExePath)

  $strings = @{
    CompanyName = 'Polish Amiga Floppy Preservation Group [pafpg.pl]'
    FileDescription = 'AmiLibGate - Windows Integration Layer for Amiga Library Execution'
    InternalName = 'AmiLibGate'
    OriginalFilename = [IO.Path]::GetFileName($ExePath)
    ProductName = 'AmiLibGate'
    Comments = 'Author: ZeeWolf; License: MIT'
    LegalCopyright = 'Copyright (c) 2026 Polish Amiga Floppy Preservation Group'
  }
  Set-VersionResource -RepoRoot $repoRoot -ExePath $ExePath -Metadata $metadata -Strings $strings
  Write-Host '[build] TCC release: icon and Windows version metadata embedded.'
}

function Assert-Configuration {
  if ($BuildType -eq 'asan' -and $Compiler -ne 'clang') {
    throw '-BuildType asan requires -Compiler clang.'
  }
  if ($Compiler -eq 'TCC' -and $Optimization -ne 'native') {
    throw 'TCC does not support CPU optimization selection. Use -Optimization native (the TCC baseline).'
  }
  if ($MsvcRuntime -eq 'dynamic' -and ($Compiler -ne 'clang' -or $Toolchain -ne 'msvc')) {
    throw '-MsvcRuntime dynamic requires -Compiler clang -Toolchain msvc.'
  }
  if ($Upx -eq 'yes') {
    if ($BuildType -in @('asan', 'unit', 'memwatch')) {
      throw '-Upx yes is supported only for dev and release builds.'
    }
    if (-not (Test-Path -LiteralPath (Join-Path $repoRoot 'build\upx.exe') -PathType Leaf)) {
      throw 'UPX requested, but build\upx.exe is missing.'
    }
  }
}

function Copy-AsanRuntime {
  $runtimeCpu = if ($Arch -eq 'win32') { 'i386' } else { 'x86_64' }
  $prefix = if ($Toolchain -eq 'msvc') { '' } else { 'lib' }
  $runtimeName = "${prefix}clang_rt.asan_dynamic-$runtimeCpu.dll"
  $compilerDir = Split-Path -Parent $compilerExe
  $runtimePath = Join-Path $compilerDir $runtimeName
  if ($Toolchain -ne 'msvc' -and -not (Test-Path -LiteralPath $runtimePath -PathType Leaf)) {
    $targetCpu = if ($Arch -eq 'win32') { 'i686' } else { 'x86_64' }
    $runtimePath = Join-Path (Split-Path -Parent $compilerDir) "$targetCpu-w64-mingw32\bin\$runtimeName"
  }
  if (-not (Test-Path -LiteralPath $runtimePath -PathType Leaf)) {
    $resourceDir = & $compilerExe -print-resource-dir
    if ($LASTEXITCODE -ne 0) {
      throw 'Failed to locate the Clang ASan runtime directory.'
    }
    $runtimePath = Join-Path ($resourceDir | Select-Object -First 1) "lib\windows\$runtimeName"
  }
  if (-not (Test-Path -LiteralPath $runtimePath -PathType Leaf)) {
    throw "ASan runtime is missing for $Arch in this Clang installation: $runtimeName"
  }
  $runtimeFiles = @($runtimePath)
  if ($Toolchain -ne 'msvc') {
    # The llvm-mingw sanitizer uses libc++, which in turn uses libunwind.
    foreach ($dependency in @('libc++.dll', 'libunwind.dll')) {
      $path = Join-Path (Split-Path -Parent $runtimePath) $dependency
      if (-not (Test-Path -LiteralPath $path -PathType Leaf)) {
        throw "ASan dependency is missing for ${Arch}: $path"
      }
      $runtimeFiles += $path
    }
  }
  foreach ($file in $runtimeFiles) {
    $destination = Join-Path (Split-Path -Parent $resolvedOutputPath) (Split-Path -Leaf $file)
    if ([IO.Path]::GetFullPath($file) -ine [IO.Path]::GetFullPath($destination)) {
      Copy-Item -LiteralPath $file -Destination $destination -Force
    }
  }
}

function Compress-WithUpx {
  if ($Upx -ne 'yes') {
    return
  }
  $name = [IO.Path]::GetFileNameWithoutExtension($resolvedOutputPath)
  $extension = [IO.Path]::GetExtension($resolvedOutputPath)
  $compressed = Join-Path (Split-Path -Parent $resolvedOutputPath) "$name-upx$extension"
  Remove-Item -LiteralPath $compressed -Force -ErrorAction SilentlyContinue
  Invoke-ExternalCommand -FilePath (Join-Path $repoRoot 'build\upx.exe') -Arguments @('--brute', '-qq', "-o$compressed", $resolvedOutputPath) -FailureMessage 'UPX compression failed.'
  if (-not (Test-Path -LiteralPath $compressed -PathType Leaf)) {
    throw "UPX did not produce $compressed."
  }
  Invoke-ExternalCommand -FilePath $compressed -Arguments @('--version') -FailureMessage 'UPX executable smoke test failed.'
}

Assert-Configuration
$compilerExe = if ($Compiler -eq 'TCC') { Resolve-Tcc } else { Resolve-Clang }
$resolvedOutputPath = Resolve-OutputPath
Ensure-OutputDirectory -Path $resolvedOutputPath
if ($BuildType -eq 'asan') {
  Copy-AsanRuntime
}
Generate-LvoHeader
Ensure-MusashiTables

if (Test-Path -LiteralPath $resolvedOutputPath) {
  Remove-Item -LiteralPath $resolvedOutputPath -Force
}

switch ($BuildType) {
  'unit' {
    $runtimeUnitOutput = Join-Path $repoRoot ("build\unit\runtime-memory-tests-{0}.exe" -f $Compiler.ToLowerInvariant())
    $unitTargets = @(
      @{
        Output      = $resolvedOutputPath
        Sources     = @('tests_unit\test_bridge_stack.c',
          'src\bridges\bridge_stack_utils.c')
        FullRuntime = $false
      },
      @{
        Output      = $runtimeUnitOutput
        Sources     = @('tests_unit\test_runtime_memory.c') +
        @($sourceFiles | Where-Object { $_ -ne 'src\flows\main.c' })
        FullRuntime = $true
      }
    )
    foreach ($unitTarget in $unitTargets) {
      Ensure-OutputDirectory -Path $unitTarget.Output
      Remove-Item -LiteralPath $unitTarget.Output -Force -ErrorAction SilentlyContinue
      $args = (Get-CompilerFlags) + @('-Iinclude')
      if ($unitTarget.FullRuntime) {
        $args += @('-Ithird_party\musashi') + (Get-BuildProfileDefines)
      }
      $args += $unitTarget.Sources + @('-o', $unitTarget.Output)
      Invoke-ExternalCommand -FilePath $compilerExe -Arguments $args -FailureMessage 'Unit test build failed.'
      Invoke-ExternalCommand -FilePath $unitTarget.Output -FailureMessage 'Unit tests failed.'
      Write-Host "[build] Unit tests OK: $($unitTarget.Output)"
    }
  }
  default {
    Invoke-WithVersionRollback -Action {
      try {
        $args = (Get-CompilerFlags) + (Get-BuildProfileDefines) + @('-Iinclude', '-Ithird_party\musashi')
        $objects = @()
        if ($BuildType -eq 'release' -and $Compiler -eq 'clang') {
          $objects += New-ReleaseResourceObject -OriginalFilename ([IO.Path]::GetFileName($resolvedOutputPath))
        }
        if ($BuildType -eq 'memwatch') {
          Ensure-OutputDirectory -Path (Join-Path $memwatchDir 'memwatch.o')
          $memwatchObject = Join-Path $memwatchDir 'memwatch.o'
          Invoke-ExternalCommand -FilePath $compilerExe -Arguments ($args + @('-c', 'src\memwatch.c', '-o', $memwatchObject)) -FailureMessage 'Failed to compile memwatch runtime.'
          $objects += $memwatchObject
          $args += @('-include', 'src\memwatch_force_include.h')
        }
        $args += $sourceFiles + $objects + @('-o', $resolvedOutputPath)
        Invoke-ExternalCommand -FilePath $compilerExe -Arguments $args -FailureMessage "$BuildType build failed."
        if ($BuildType -eq 'release' -and $Compiler -eq 'TCC') {
          Set-TccReleaseResources -ExePath $resolvedOutputPath
        }
        Compress-WithUpx
      } finally {
        Remove-ReleaseTempFiles
        if ($BuildType -eq 'memwatch') {
          Remove-Item -LiteralPath (Join-Path $memwatchDir 'memwatch.o') -Force -ErrorAction SilentlyContinue
        }
      }
    }
    Write-Host "[build] OK: $resolvedOutputPath"
  }
}
