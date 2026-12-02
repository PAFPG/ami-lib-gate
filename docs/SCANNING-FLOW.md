# Scanning Flow

This document describes how each scan-oriented flow works today, in what order internal engines are called, and when recursion or nested scanning is attempted.

This is the host orchestration order. An emulated library or client may itself
open another library; "only" below does not forbid such guest-side dependencies.
Filename extensions select probing paths, not recognition results: recognition
still comes from the emulated libraries.

## Important: there is no single global pipeline

There is no top-level orchestration that always does `xvs -> xfd -> xad -> xpk` for every file.

Each CLI flow is separate:

- `ami-lib-gate xvs scan`: antivirus scan driven by `xvs.library`, with optional help from `xfdmaster.library` and `xadmaster.library`
- `ami-lib-gate xfd scan`: cruncher recognition driven by `xfdmaster.library`, with optional nested archive/image descent via `xadmaster.library`
- `ami-lib-gate xfd scan-embedded`: embedded-crunched-region scan driven only by `xfdmaster.library`
- `ami-lib-gate xad scan`: archive/filesystem recognition driven only by `xadmaster.library`
- `ami-lib-gate xpk scan`: packer recognition driven only by `xpkmaster.library`
- `ami-lib-gate fileid scan`: identification driven by `FileID.library`
- `ami-lib-gate idm scan`: identification driven by `Idm.library`
- `ami-lib-gate id scan`: explicit sequential probing by Idm, FileID, XFD, XAD and XPK for a single input

## Quick matrix

| CLI flow            | Primary engine      | Secondary engines                        | Recursive/nested scan |
| ------------------- | ------------------- | ---------------------------------------- | --------------------- |
| `xvs scan`          | `xvs.library`       | `xfdmaster.library`, `xadmaster.library` | yes                   |
| `xfd scan`          | `xfdmaster.library` | `xadmaster.library`                      | yes                   |
| `xfd scan-embedded` | `xfdmaster.library` | none                                     | no                    |
| `xad scan`          | `xadmaster.library` | none                                     | no                    |
| `xpk scan`          | `xpkmaster.library` | none                                     | no                    |

## Shared `--debug-scan`

`--debug-scan` is parsed as a common flow option.

Current behavior:

- `xvs scan`: detailed nested trace for top-level files, archives, ADF filesystems, and nested entries
- `xfd scan`: detailed nested trace for top-level files and archive entries
- `xfd scan-embedded`: top-level trace
- `xad scan`: top-level trace
- `xpk scan`: top-level trace

The trace uses `begin`, `step`, and `done` records. When a flow has nested work, a final `*-overhead` step is emitted so substep timings add up to the top-level total as closely as possible.

## `xvs scan`

### Top-level dispatch

`xvs scan` first classifies the input path as either:

- ADF path: `scan_single_adf(...)`
- non-ADF path: `scan_single_path(...)` chooses archive probing or raw file scanning

This means `xvs` does not have one fixed internal order for every input type.

### ADF input order

For an ADF file the order is:

1. Read the host file into RAM.
2. Run bootblock recognition with `xvs.library`.
3. Run sector scanning with `xvs.library` across all sectors.
4. If XAD descent is allowed, enumerate filesystem/archive entries inside the ADF with `xadmaster.library`.
5. For each extracted ADF entry:
   - if the extracted payload looks like another ADF image, recurse into ADF scanning
   - else if nested archive probing is allowed, try nested XAD archive descent
   - else scan the extracted file buffer with `xvs.library`, and optionally `xfdmaster.library`

So for ADF input the effective order is:

- `xvs` bootblock and sector scan first
- `xad` filesystem descent second, if enabled
- `xvs` file scanning inside extracted entries
- `xfd` only when a file buffer needs decrunch/unlink assistance

### Non-ADF input order

For a non-ADF file the order depends on archive probing conditions.

`xvs` tries XAD archive descent first when at least one of these is true:

- `--deep` is enabled
- the filename has a known archive/disk-image extension such as `.zip`, `.lha`, `.dms`, `.zom`, `.wrp`

If archive probing is attempted, the order is:

1. Try host-side archive listing/extraction with `xadmaster.library`.
2. For each extracted entry:
   - if it looks like an ADF image, run the ADF flow described above
   - else if nested archive probing is allowed, recurse through XAD again
   - else scan the extracted buffer with `xvs.library`, optionally with `xfdmaster.library` help
3. If the top-level file is not recognized as an archive, or archive probing is disabled/skipped, fall back to raw file scanning.

So for many non-ADF files the effective order is:

- `xad` first
- then `xvs`
- then `xfd` only when raw/extracted file scanning needs decrunch or unlink assistance

### Raw file scanning inside `xvs`

Raw file scanning is done by `xvs_check_file(...)` first.

`xfdmaster.library` is consulted only when all of these are true:

- `--no-decrunch` was not used
- `xfdmaster.library` initialized successfully
- the initial `xvs` result is not already a virus hit
- the file type is still `data file` or `unknown`

When that happens, `xvs` tries:

1. XFD unlink recognition and split-part rescanning if `--unlink` is enabled
2. XFD decrunching and rescanning of the decrunched buffer

So inside raw file scanning the order is:

- `xvs` first
- `xfd` second, conditionally

### `xvs` switches that change scan flow

- `--no-decrunch`: disables all `xfd` help inside `xvs`
- `--no-unlink`: disables the XFD linker/unlink handling enabled by default in XVS; `--unlink` belongs to the XFD flow, not XVS
- `--no-unarchive`: disables XAD descent into file archives
- `--no-undisk`: disables XAD descent into disk images
- `--depth N`: limits XAD descent depth; `0` disables XAD descent completely
- `--deep`: try archive probing even when the path has no known archive extension

### Depth semantics in `xvs`

- default depth is `1`
- hard limit is `16`
- `0` means no XAD archive/filesystem descent
- disk-image entries do not consume an extra depth level

That last rule is important for DMS-like cases: entering `<disk-image>` keeps the same XAD depth budget for the files inside that image.

## `xfd scan`

### Top-level input order

For the top-level file the order is:

1. Read the host file into RAM.
2. Run XFD buffer recognition.
3. If `--unlink` is enabled, linker recognition/unlink analysis is part of that XFD recognition step.
4. If still not recognized and `--recog-segment` is enabled, run XFD segment recognition.
5. If still not recognized and XAD depth is not `0`, try archive/image descent through `xadmaster.library`.

So for the top-level file the order is:

- `xfd` first
- optional `xfd` segment recognition second
- `xad` only after XFD did not recognize the payload

### Nested archive entry order in `xfd`

Inside extracted archive entries the order is slightly different.

For each extracted entry, `xfd` first tries nested XAD descent before running XFD recognition on that extracted payload.

The per-entry order is:

1. If the extracted payload can still be treated as nested archive/image content within the current depth budget, try nested XAD descent first.
2. If nested XAD descent did not handle it, run XFD buffer recognition on the extracted payload.
3. If still not recognized and `--recog-segment` is enabled, run XFD segment recognition on that extracted payload.

That means the top-level file prefers `xfd` first, but nested archive entries prefer `xad` first.

### XAD fallback for disk images

If XAD archive scanning says the container is available but yields zero entries, `xfd scan` still has a fallback path for disk-image-style content.

In that case it tries a one-entry `<disk-image>` extraction through XAD decrunching and scans that synthetic entry, as long as disk-image descent is enabled and depth allows it.

### `xfd` switches that change scan flow

- `--unlink`: enable linker recognition/unlink handling during XFD recognition
- `--recog-segment`: enable segment recognition after failed buffer recognition
- `--no-unarchive`: disable XAD descent into file archives
- `--no-undisk`: disable XAD descent into disk images
- `--depth N`: limit XAD descent depth; `0` disables XAD descent completely

### Depth semantics in `xfd`

`xfd scan` now mirrors `xvs`:

- default depth is `1`
- hard limit is `16`
- `0` disables XAD archive/image descent
- disk-image entries do not consume an extra depth level

## `xfd scan-embedded`

`xfd scan-embedded` is a separate scan mode. It does not use `xadmaster.library`, `xvs.library`, or `xpkmaster.library`.

Order:

1. Read the host file into RAM.
2. Run `xfd_scan_data(...)` across the full buffer to search for embedded crunched regions.
3. If `XFDSDF_USEEXTERN` was requested and the slave rejects it with `XFDERR_NOTSUPPORTED`, retry once without the external-scan flag.
4. Print matches.
5. Write extracted embedded regions to `ScannedFile.NN` or the requested base name.

Switches that affect this flow:

- `--no-extern`: disable `XFDSDF_USEEXTERN`
- `--scan-odd`: enable odd-address scanning; requires `68020+`

## `xad scan`

`xad scan` is a flat recognition flow. It does not call `xvs`, `xfd`, or `xpk`.

Order:

1. Read the host file into RAM.
2. Run `xad_recog_file(...)`.
3. In verbose/info-oriented cases, optionally probe `xadGetInfo` defaults.
4. Print recognition result.

Important consequences:

- `xad scan` does not recurse into nested archives
- `xad scan` does not scan extracted files for viruses or crunchers
- it answers only: "what archive/filesystem format is this payload?"

## `xpk scan`

`xpk scan` is also a flat recognition flow. It does not call `xvs`, `xfd`, or `xad`.

Order:

1. Read/stat the input file size.
2. Run `xpk_examine_file(...)`.
3. Print the recognized XPK method, if any.

Important consequences:

- no nested recursion
- no archive traversal
- no antivirus scan
- no handoff to `xfd` or `xad`

## Practical summary

If the question is "which engine runs first?", the answer depends on the flow and the input type:

- `xvs scan` on ADF: `xvs` first, then `xad`, then `xvs`/`xfd` on extracted files
- `xvs scan` on likely archive: `xad` first, then `xvs`, then `xfd` if needed
- `xfd scan`: `xfd` first, then `xfd` segment recognition, then `xad` if still not recognized
- `xfd scan` inside nested archive entries: `xad` first, then `xfd`
- `xad scan`: only `xad`
- `xpk scan`: only `xpk`
- `xfd scan-embedded`: only `xfd`
