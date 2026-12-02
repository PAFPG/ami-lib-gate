# Library loading and initialization notes

This note describes loading and initializing Amiga libraries in the runner,
with emphasis on `xfdmaster.library` and `xfdRecogBuffer`. See
[the memory map](MEMORY-MAP.md) for current addresses and
[installation instructions](../README.md#install-amiga-libraries) for library
paths, including optional `amiga_020/` overrides.

## Scope

- Platform: 68k emulation via Musashi.
- Relevant path: HUNK/AUTOINIT based library load.
- Goal: deterministic behavior without fallback heuristics.

## Working initialization flow

1. Load library image and resolve AUTOINIT metadata.
2. Build vector table from AUTOINIT function table entries.
3. Install LVO vectors into the emulated library base.
4. Call library functions through LVO stubs.
5. Validate return path and stop marker behavior for each LVO call.

## xvs.library flow differences (important)

`xvs.library` ended up requiring a stricter bootstrap sequence than `xfdmaster.library`:

1. Open library first (`OpenLibrary("xvs.library", 33)`) and verify version.
2. Resolve `rt_Init` from Resident metadata captured during HUNK load.
3. Call `rt_Init` directly (absolute call), passing seglist BPTR and exec base context.
4. Accept runtime base from returned registers only if it is a valid runtime candidate (loaded range or heap range).
5. Lock that runtime base and run `xvsSelfTest` via LVO (`-30`) before normal API calls.

Practical difference vs XFD:

- XFD path was solved primarily by correct AUTOINIT vector installation (short offsets relative to `funcTable`).
- XVS path depends additionally on deterministic `rt_Init` execution and runtime-base selection from return registers.
- For XVS, a successful `OpenLibrary` alone is not sufficient: `rt_Init` and `xvsSelfTest` must both return cleanly.

## Critical rules (resolved issues)

- AUTOINIT short offsets must be interpreted relative to the function table base (`funcTable`), not generic code base.
- Incorrect base for short offsets causes wrong vector targets and broken recognition paths.
- For `xfdRecogBuffer` (`LVO -54`), proper vector mapping is required to populate `xfdbi_PackerName` correctly.
- Do not add fallback packer-name inference (no source scan/linker/decrunch-name fallback).
- Treat recognition output as authoritative only when native XFD fields are filled by real library execution.
- For `xvs.library`, only accept initialized state after: version check + `rt_Init` return + valid runtime base + `xvsSelfTest` success.

## Diagnostics that proved useful

- One-time trace of vector pointer and resolved target for key LVOs.
- Local disassembly dump around unresolved/non-returning call sites.
- Last/previous executed PC tracking to diagnose non-returning LVO calls.
- Explicit logging of `recognized`, `packer_name`, `error_code`, `error_text` in XFD skeleton output.

## `xfdRecogBuffer` contract reminder

- Input fields required in `xfdBufferInfo`:
  - `xfdbi_SourceBuffer`
  - `xfdbi_SourceBufLen`
  - optionally `xfdbi_Flags` (V37+)
- On success (`TRUE`):
  - `xfdbi_PackerName` must be initialized
  - `xfdbi_PackerFlags` and related metadata become valid
- On unknown format (`FALSE`):
  - expect `packer_name` absent (`<none>`) and non-zero error path

## Test guidance

- Keep dedicated XFD pytest coverage in `tests_e2e/tests/xfd/test_scan.py`.
- Validate both positive and negative recognition cases.
- Use the fixture-managed corpus under `tests_e2e/fixtures/xfd/` for recognition regression; it is not part of the public source export.
- Always run full regression via `./.venv/Scripts/python.exe -m pytest -q tests_e2e/tests --ami-lib-gate-mode all --ami-lib-gate-target dev` after bridge or mapping changes.
