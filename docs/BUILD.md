# AmiLibGate Build

## Native Linux development build

In a Debian shell (including Debian WSL), start in the repository root with
`build-essential` and Python 3 installed:

```sh
make -j4
make check
build/linux/ami-lib-gate --version
```

This produces a native ELF executable from the shared CLI, library bridges and
Musashi core. No Wine, Windows compiler, guest libraries, ROM or Python packages
are needed for the build or `make check`. The checks run both C unit suites and
a generated harmless HUNK that only returns a number. The build regenerates the
LVO registry under `build/linux/`, copies `assigns.ini` beside the executable and
reads the checked-in version header without allocating a Windows build number.
`make clean` removes only the Linux build directory.

For library operations, supply a separately installed guest tree. For example,
`build/linux/ami-lib-gate --amiga ./amiga fileid scan README.md` uses the real
`FileID.library`. Use the guest library names and directory casing shown in the
[installation guide](../README.md#install-amiga-libraries) on case-sensitive
filesystems. Quote wildcard patterns so the CLI, rather than the shell, expands
them. Linux handles batches serially; XVS `--jobs` and the Windows binary stdio
helper are not ported. There is no Linux release packaging.

## Windows build commands

- Default dev build: `./build.ps1`
- Root x64/SSE2 Clang release build: `.\build.ps1 -BuildType release -Compiler clang -Optimization sse2`
- TCC release build: `.\build.ps1 -BuildType release`
- Memwatch build: `./build.ps1 -BuildType memwatch`
- AddressSanitizer build: `.\build.ps1 -BuildType asan -Compiler clang`
- Dist release bundle: `./release.ps1`

## Common Build Parameters

| Parameter | Values | Default |
| --- | --- | --- |
| `BuildType` | `dev`, `release`, `memwatch`, `unit`, `asan` | `dev` |
| `Compiler` | `TCC`, `clang` | `TCC` |
| `Arch` | `win32`, `win64` | `win64` |
| `Optimization` | `native`, `sse2`, `sse42`, `avx2` | `native` |
| `Toolchain` | `msvc`, `mingw-ucrt`, `mingw-msvcrt` | `mingw-ucrt` |
| `MsvcRuntime` | `static`, `dynamic` | `static` |
| `Upx` | `no`, `yes` | `no` |
| `OutputPath` | Executable path, absolute or relative to the repository | Profile-specific |

`Compiler` is honored for dev, release, memwatch and unit builds. ASan requires
Clang. `Toolchain` applies only to Clang; TCC uses its own headers/runtime.
`MsvcRuntime` selects the MSVC CRT; requesting `dynamic` for another compiler or
toolchain is an error. Clang honors the CPU optimization for every profile.
TCC accepts only `native`, meaning its normal baseline, not host-specific tuning.
ASan copies its architecture-specific runtime DLL next to the executable (plus
`libc++.dll` and `libunwind.dll` for MinGW) and fails if a runtime dependency is
absent. UPX is supported only for dev and release builds and
creates a companion `-upx.exe`; an explicitly requested but missing UPX is an error.
Keep Win32 and Win64 ASan outputs in separate directories because the MinGW
runtime dependencies have identical filenames but different architectures.

## Toolchain Setup

Use Windows PowerShell or PowerShell 7, Python 3, and a Windows C compiler.
Create a virtual environment if desired (`python -m venv .venv`); the build
uses `.venv/Scripts/python.exe` when present, otherwise `python.exe` from PATH.
No Python packages or Amiga libraries are needed to compile or run C unit tests.

- TCC: `TCC_x64` (`TCC_x86` for win32), then `tcc.exe` on PATH.
  Each installation needs a complete Windows header/import-library set. If an old
  Win32 TCC package lacks `include\winapi\winnls.h`, copy that architecture-neutral
  header from the corresponding complete TCC Win64 installation.
- Clang/MSVC: `CLANG_MSVC`, then `clang.exe` on PATH (validated as an MSVC target).
- Clang/MinGW UCRT: `CLANG_MINGW_UCRT` must point to the matching llvm-mingw compiler.
- Clang/MinGW MSVCRT: `CLANG_MINGW_MSVCRT` must point to the matching llvm-mingw compiler.
- Process environment values take precedence over saved user values. Invalid
  configured paths fail rather than switching to another compiler.
- MSVC builds require separate MSVC tools and Windows SDK installations: the LLVM
  archive does not include `windows.h`. llvm-mingw includes its Windows headers
  and import libraries and does not require Visual Studio.
- Only release builds embed `resources\icon.ico`, with either compiler and before
  UPX compression. Clang also embeds version resources using `llvm-rc.exe`.
  TCC uses the bundled Windows resource helper after linking; neither compiler
  requires an external icon editor. Optional UPX compression requires a separately
  installed `build\upx.exe`.
  Dev, MEMWATCH, unit, and ASan builds do not embed the application icon.

Configure directly (or use **Configure: Compiler paths** if you have the development checkout with VS Code tasks):

```powershell
.\configure-compiler-path.ps1 -CompilerTarget mingw-ucrt -CompilerPath 'C:\llvm-mingw\bin\clang.exe'
.\build.ps1 -BuildType release -Compiler clang -Toolchain mingw-ucrt -Optimization sse2
.\build.ps1 -BuildType dev -Compiler clang -Toolchain msvc -MsvcRuntime dynamic
```

The configuration script saves a user environment variable; new builds read it
without restarting VS Code unless an older process-level value overrides it.
For `.\release.ps1`, configure both `CLANG_MINGW_UCRT` (Win64) and
`CLANG_MINGW_MSVCRT` (Win32).

The VS Code **Build** task prompts for all eight common parameters, including
an optional output path (empty uses the profile default). Values are passed as
environment data, so paths containing spaces or PowerShell metacharacters remain
literal. Unsupported combinations still fail with the build script's diagnostics.
The **Release** task explicitly passes `-Upx yes`, producing four original and
four compressed executables. It prompts separately for host E2E (`none`, `smoke`,
`full`) and the Windows Sandbox smoke test (`no`, `yes`). The task defaults to
host `smoke` and Sandbox `no`; direct script invocation defaults to `-Upx no`,
`-E2E none` and no Sandbox.

The main build outputs are `ami-lib-gate.exe` and `ami-lib-gate-release.exe`.
All other release variants are emitted into `dist/`.

Before compiling, every Windows build regenerates `include/lvo.h` from `resources/LVOs.i` with
`scripts/generate_lvo_header.py`. The executable uses this compiled registry and
does not require `LVOs.i` at runtime. To regenerate it manually:

```powershell
./.venv/Scripts/python.exe scripts/generate_lvo_header.py
```

Builds select an explicit target triple for the requested architecture and toolchain.
The distribution bundle always uses Clang/MinGW, with UCRT for Win64 and MSVCRT
for Win32, independent of local defaults.

## Unit Tests and MEMWATCH

`./build.ps1 -BuildType unit` builds and runs the bridge stack and runtime
memory tests. Add `-Compiler clang` to run them with Clang. These tests are
self-contained and do not require sample files or guest libraries. The extended
integration corpus is not distributed.

MEMWATCH is an optional GPL-licensed dependency, not included in the source
distribution. To use `-BuildType memwatch`, obtain MEMWATCH 2.71 from
<https://github.com/linkdata/memwatch> and replace `src/memwatch.c` and
`include/memwatch.h` with the original files. The supplied placeholders fail
with download instructions when a MEMWATCH build is attempted. See
[THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md) before redistributing such a build.

## Release variants

| Command | Compiler | Output file | Minimum CPU features | User guidance |
| --- | --- | --- | --- | --- |
| `.\build.ps1 -BuildType release -Compiler clang -Optimization sse2` | clang | `ami-lib-gate-release.exe` | x64, SSE2 | Local release binary used by the test harness |
| `./release.ps1` | clang | `dist/ami-lib-gate.exe` | x64, SSE2 | Recommended general-purpose download |
| `./release.ps1` | clang | `dist/ami-lib-gate-win32.exe` | x86, SSE2 | 32-bit compatibility build, MSVCRT |
| `./release.ps1` | clang | `dist/ami-lib-gate-sse42.exe` | x86-64-v2 | Higher baseline for newer CPUs |
| `./release.ps1` | clang | `dist/ami-lib-gate-avx2.exe` | x86-64-v3 | Optional optimized build |

Prefer `dist/ami-lib-gate.exe` for general distribution. The default build profile
is x64/SSE2 for distribution. Individual Clang builds default to machine-specific
`native`; do not distribute them as baseline binaries. All bundled release
variants use Clang/MinGW: Win64 uses UCRT and Win32 uses MSVCRT, regardless of
the default dev compiler.

`release.ps1` rebuilds `dist/`, checks `--version` on every executable, and
fails on build, version or smoke-test errors. It accepts `-OutputPath <directory>`
(default `dist`) and `-Upx no|yes` (default `no`). Use `.\release.ps1 -Upx yes`
to also create and smoke-test compressed copies; this requires `build/upx.exe`.
Only known executable outputs are removed on rebuild, never an arbitrary output
directory recursively. Unrelated files in an existing output directory are retained.
The output includes `assigns.ini`, licenses, `docs/RELEASES.md` and a
`SHA256SUMS.txt` manifest. Publish under `vX.Y.Z`, matching `--version`;
per-compiler build counters are not part of the tag.

### Host release E2E

- `-E2E none` skips host E2E, not the built-in version/resource checks.
- `-E2E smoke` runs the public synthetic guest-program checks on the host. It
  exercises the CLI and emulator without private data, Amiga libraries, or
  Python test dependencies. It is not the C unit suite or a Sandbox run.
- `-E2E full` runs the private pytest suite (including performance cases in
  measurement-only mode). It requires the private fixture and guest library
  trees and a checkout-local `.venv` with `requirements-test.txt` installed.
  The release script looks in the current checkout first, then in the matching
  `..\..\private\ami-lib-gate` checkout. It fails if the suite is unavailable.

Both host suites use the freshly built, uncompressed x64/SSE2
`ami-lib-gate.exe` from the initiating checkout's release output, even when
`full` runs from the private checkout. A host test failure stops the release
before packaging. `-RunReleaseTests` is an independent opt-in.

### Windows Sandbox release smoke test

On a Windows host with Windows Sandbox enabled, run
`.\release.ps1 -RunReleaseTests` to test the freshly generated baseline x64/SSE2
non-UPX ZIP in a clean guest before generating `SHA256SUMS.txt`. Sandbox is
opt-in; existing host-side version and resource checks still run with or without
it. A Sandbox smoke failure fails the release command.

To recheck an existing baseline ZIP without rebuilding, substitute its actual
build number below:

```powershell
.\scripts\invoke-sandbox-smoke.ps1 `
    -PackagePath (Resolve-Path '.\dist\ami-lib-gate-<number>.zip').Path `
    -TestScript (Resolve-Path .\scripts\test-sandbox-release.ps1).Path
```

The guest verifies that the packaged CLI starts and reads the bundled
`assigns.ini`, loads and runs a generated 68k HUNK returning 7 through `exe`,
and reports a missing HUNK with exit code 1. It requires no fixture directory,
third-party Amiga libraries, guest ROM or private data. It does not cover
library-backed commands or other executable variants.

## Documentation Checks

Run `./scripts/validate_docs.ps1` from the repository root to check document
locations, `UPPER-KEBAB-CASE.md` filenames and local Markdown links, including filename case.
Project documents live in `docs/`; directory-local `README.md` files stay beside
their content. `AGENTS.md` and `.github/copilot-instructions.md` keep their
tool-required names and locations.

## Release metadata checks

[`version.psd1`](../version.psd1) stores the version and build number. A Windows
release reserves one number for all variants; unit tests do not advance it.
Use `scripts\test-version.ps1` and `scripts\test-windows-resources.ps1` in
PowerShell to verify metadata and post-link resource updates.

To repackage staged variants without building again, run
`.\scripts\package-release.ps1 -SourcePath dist -BuildNumber <number> [-IncludeUpx]`.
The [package manifest](../release-packages.psd1) controls the ZIP contents.
