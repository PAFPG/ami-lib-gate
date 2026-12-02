# AmiLibGate Usage

## Main commands

```text
ami-lib-gate <command> <arguments> [switches]
```

Available commands:

- `xvs`
- `xad`
- `xfd`
- `xpk`
- `fileid`
- `idm`
- `id`
- `exe`

Global options for flows (where supported):

- `--trace` internal diagnostics
- `--verbose` extended output
- `--brief` compact output on selected commands (for example `xvs scan`)
- `--debug-scan` per-step nested scan trace with timings on supported scan flows
- `--ignore-missing-lvo` continue execution using the legacy `D0` pass-through behavior when an emulated library call is not implemented
- `--color` ANSI colors
- `--no-color` disable ANSI colors
- `--max-cycles N[K|M|G]` override 68k cycle budget (for example `500K`, `3.6M`, or `1G`)
- `--no-max-cycles` disable the cycle budget (an unresponsive guest can run indefinitely)
- `--cpu <68000|68020|68030|68040>` select emulated CPU model
- `--mem <MB>` select emulated RAM size in MB (default 16; 1..16 on 68000, 1..512 on 68020+)
- `--amiga <dir>` or `--amiga=<dir>` use an alternate Amiga files root; library loading on 68020/68030/68040 checks the sibling `amiga_020/libs/` overrides before the base library path
- `--output-dir <dir>` write default output files into `<dir>` (created recursively when missing)
- `--progress [sec]` show periodic batch progress on supported wildcard scan commands
- `--recursive` enable recursive wildcard expansion on supported commands

Global exit codes:

- `0` success
- `1` runtime failure in selected command
- `2` invalid arguments or usage error
- `3` virus detected (`xvs` flow only)

---

## XVS flow

```text
ami-lib-gate xvs list
ami-lib-gate xvs scan <input_file|wildcard|path> [--tag] [--summary] [--progress [sec]] [--recursive] [--no-decrunch] [--no-unlink] [--no-unarchive] [--no-undisk] [--depth N] [--deep] [--debug-scan] [--jobs N]
ami-lib-gate xvs repair <input_file|wildcard|path> [--summary] [--progress [sec]] [--recursive] [--no-decrunch] [--no-unlink] [--no-unarchive] [--no-undisk] [--depth N] [--deep] [--debug-scan] [--jobs N]
```

- Detects and repairs known viruses via `xvs.library`
- `--tag` is supported only with `scan`
- `--depth N` limits XAD archive and disk-image descent depth
- `--deep` forces archive and disk recursion even without known archive extensions
- `--jobs N` spawns parallel worker processes for wildcard and path batches on Windows; omit it on Linux for serial batches
- `--progress [sec]` is useful for larger wildcard batches
- Worker-only internal flags `--worker-manifest`, `--worker-start`, and `--worker-count` exist for spawned workers and are not intended for normal manual use
- Common options: `--brief`, `--summary`, `--recursive`, `--debug-scan`
- Exit codes: `0` no virus found, `1` runtime/scan error, `2` invalid args, `3` virus detected

## XFD flow

```text
ami-lib-gate xfd list
ami-lib-gate xfd scan <input_file|wildcard|path> [--no-unarchive] [--no-undisk] [--depth N] [--unlink] [--recog-segment] [--summary] [--tag] [--progress [sec]] [--recursive] [--debug-scan]
ami-lib-gate xfd scan-embedded <input_file> [output_base] [--no-extern] [--scan-odd]
ami-lib-gate xfd unpack <input_file|wildcard|path> [output_file] [--multi-pass] [--pass <password>] [--test-hunk] [--cpu-check] [--unlink] [--recog-segment] [--recursive]
```

- Detects and decrunches packed inputs via `xfdmaster.library`
- `scan-embedded` searches for embedded crunched areas inside a single input file
- `--depth N` limits archive and disk-image descent depth for `scan`
- `--unlink` is supported only with `scan` and `unpack`
- `--recog-segment` is supported only with `scan` and `unpack`
- `--tag` and `--progress [sec]` are supported only with `scan`
- `--no-extern` and `--scan-odd` are supported only with `scan-embedded`
- `--scan-odd` requires CPU `68020` or newer
- `--multi-pass`, `--pass`, `--test-hunk`, and `--cpu-check` are supported only with `unpack`
- `--cpu-check` follows direct control flow through saved `HUNK_CODE` sections with the Musashi decoder and reports reachable 68020/68030/68040 opcodes; indirect call and jump targets may be omitted
- Common options: `--summary`, `--recursive`, `--debug-scan`
- Exit codes: `0` success, `1` runtime/scan error, `2` invalid args

## XAD flow

```text
ami-lib-gate xad list
ami-lib-gate xad scan <input_file|wildcard|path> [--summary] [--progress [sec]] [--recursive]
ami-lib-gate xad contents <archive_file>
ami-lib-gate xad unpack <input_file|wildcard|path> [output_file] [--entry N | --file archive/path] [--pass PASSWORD] [--recursive]
```

- Inspects and unpacks archives via `xadmaster.library`
- `contents` does not support wildcard input
- `--entry N` and `--file archive/path` are supported only with `unpack`
- Use either `--entry` or `--file`, not both
- `--pass PASSWORD` is supported only with `unpack`
- `--progress [sec]` is supported only with `scan`
- Common options: `--summary`, `--recursive`
- Exit codes: `0` success, `1` runtime/scan error, `2` invalid args

## XPK flow (current state)

```text
ami-lib-gate xpk list
ami-lib-gate xpk scan <input_file|wildcard|path> [--pass <password>] [--summary] [--progress [sec]] [--recursive]
ami-lib-gate xpk pack <input_file|wildcard|path> --method <PACKER|ALL> [--pass <password>] [--pack-mode <0..100>] [--transport <mem|file|stream>] [--recursive]
ami-lib-gate xpk unpack <input_file|wildcard|path> [output_file] [--pass <password>] [--transport <mem|file|stream>] [--recursive]
ami-lib-gate xpk bench <input_file|wildcard|path> [--pass <password>] [--methods <M1,M2,...>]
ami-lib-gate xpk bench --size <bytes|K|M|G> [--pass <password>] [--methods <M1,M2,...>]
```

### XPK notes

- Lists, identifies, packs, unpacks, and benchmarks packers from `xpkmaster.library`
- `--method ALL` tries all packers reported by `XpkQuery`
- `--transport mem|file|stream` forces transport mode
- `--summary` and `--progress [sec]` are supported only with `scan`
- `--recursive` is supported on wildcard and path-based operations
- Default output location (when not explicitly provided): current working directory or `--output-dir <dir>` if set
- Temp artifacts (`amiga/T/ami_lib_gate_xpk_*.in/.out`) are cleaned by flow logic
- Progress is displayed for packing and unpacking
- Exit codes: `0` success, `1` runtime/scan error, `2` invalid args

## FileID flow

```text
ami-lib-gate fileid list
ami-lib-gate fileid scan <input_file|wildcard|path> [--recursive] [--progress [sec]]
```

- `list` enumerates the file types exposed by the emulated `FileID.library`
- `scan` identifies files through the emulated `FileID.library`
- `scan --host-read` reads the file on the host system and calls `FIIdentify()` directly
- Supports direct files, wildcard input, directory input, and recursive expansion
- Exit codes: `0` all files identified, `1` runtime or identification error, `2` invalid args

## ID flow

```text
ami-lib-gate id scan <input_file>
```

- Runs Idm, FileID, XFD, XAD, and XPK recognition sequentially for one input file
- Prints one labeled result line for each recognition backend
- Supports the common runtime options such as `--cpu`, `--mem`, `--max-cycles`, `--color`, and `--no-color`
- Exit codes: `0` probes completed, `1` all probes failed, `2` invalid args

## Idm flow

```text
ami-lib-gate idm list
ami-lib-gate idm scan <input_file|wildcard|path> [--recursive] [--progress [sec]]
```

- Lists file types and identifies files through the emulated `Idm.library`
- Requires 68020 or newer; this flow selects 68020 by default
- Supports the common runtime options
- Exit codes: `0` command completed (including unknown types), `1` runtime/identification error, `2` invalid args

## EXE flow

```text
ami-lib-gate exe <amiga_executable_path_in_amiga_dir> [--stack BYTES] [-- <arg1 arg2 ...>]
```

- Runs an Amiga executable in the emulated runtime
- Uses a 4096-byte guest CLI stack by default; `--stack BYTES` accepts 4..65536 bytes in multiples of 4
- Executable arguments are passed after `--`
- Supports the common global options such as `--cpu`, `--mem`, `--max-cycles`, `--color`, and `--no-color`
- Guest program exit code (D0) is printed in output; process exit code still reports runner status
- Exit codes: `0` runner success, `1` runner/runtime failure, `2` invalid args

## Flow quick examples

Run these from PowerShell in the executable directory with your own files under
`inputs/`. Neither these sample inputs nor the required Amiga programs/libraries
are bundled.

`xvs`:

- `./ami-lib-gate.exe xvs scan inputs/disk.adf`
- `./ami-lib-gate.exe xvs repair inputs/disk.adf` (use a backup; repair modifies files)
- `./ami-lib-gate.exe xvs scan "inputs/*.adf" --recursive`
- `./ami-lib-gate.exe xvs list`

`xfd`:

- `./ami-lib-gate.exe xfd scan inputs/crunched.bin`
- `./ami-lib-gate.exe xfd unpack inputs/crunched.bin out.bin`
- `./ami-lib-gate.exe xfd unpack inputs/crunched.bin`
- `./ami-lib-gate.exe xfd scan "inputs/*" --recursive`

`xad`:

- `./ami-lib-gate.exe xad scan inputs/sample.lha`
- `./ami-lib-gate.exe xad contents inputs/sample.lha`
- `./ami-lib-gate.exe xad unpack inputs/sample.lha`
- `./ami-lib-gate.exe xad unpack inputs/sample.lha --entry 1`

`xpk`:

- `./ami-lib-gate.exe xpk list`
- `./ami-lib-gate.exe xpk scan inputs/sample.xpk`
- `./ami-lib-gate.exe xpk pack inputs/input.bin --method BZP2 --cpu 68020`
- `./ami-lib-gate.exe xpk unpack inputs/sample.xpk`
- `./ami-lib-gate.exe xpk bench inputs/input.bin --methods BZP2,SQSH --cpu 68020`

`exe`:

- `./ami-lib-gate.exe exe c:LHA`
- `./ami-lib-gate.exe exe c:A68k -- meminfo.s`

## AmigaDOS assigns

`assigns.ini` next to the executable maps AmigaDOS assigns to host directories.
Relative values are resolved against the active Amiga root (`amiga` by default,
or the directory selected with `--amiga`). Assign names are case-insensitive.

```ini
[assigns]
SYS=.
LIBS=libs
C=c
```