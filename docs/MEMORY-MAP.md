# AmiLibGate Memory Map

Reviewed on 2026-10-22 against [shim_api.h](../include/shim_api.h),
[m68k_mem_utils.c](../src/68k/m68k_mem_utils.c), and
[bridge_stack_utils.c](../src/bridges/bridge_stack_utils.c).

- The default host-backed address space is 16 MB: `0x00000000 .. 0x00FFFFFF`.
- `--mem` accepts 1..16 MB on 68000 and 1..512 MB on 68020/68030/68040.
- For RAM above 2 MB, pointer-range validation permits nonzero addresses in
  `0x00000001 .. 0x000FFFFF` and `0x00200000 .. RAM_SIZE - 1`.
- The `0x00100000 .. 0x001FFFFF` hole is excluded in that configuration.
  `0x00A00000 .. 0x00FFFFFF` is not excluded by the current validator.
- With RAM at or below 2 MB, nonzero in-buffer ranges are accepted; the heap
  base and end adapt to the configured size. Fixed flow staging addresses may
  still prevent particular commands from operating with small RAM settings.

## Static regions and fixed addresses

| Range / Address            |                   Size | Purpose                                                 | Source                      |
| -------------------------- | ---------------------: | ------------------------------------------------------- | --------------------------- |
| `0x00000000 .. 0x000003FF` |                   1 KB | Vector table area (incl. reset vectors)                 | `VEC_BASE`                  |
| `0x00000400`               |                    2 B | Bootstrap stub (RTS)                                    | `BOOTSTRAP_PC`              |
| `0x00000420`               |                    4 B | TRAP #15 handler (`ILLEGAL; RTS`)                       | `TRAP15_HANDLER`            |
| `0x000004A0`               | small trampoline block | XVS LVO trampoline                                      | `EXEC_TRAMPOLINE_XVS_LVO`   |
| `0x000004C0`               | small trampoline block | XFD LVO trampoline                                      | `EXEC_TRAMPOLINE_XFD_LVO`   |
| `0x00000520`               | small trampoline block | XAD LVO trampoline                                      | `EXEC_TRAMPOLINE_XAD_LVO`   |
| `0x00000580`               | small trampoline block | ABS call trampoline                                     | `EXEC_TRAMPOLINE_ABS_CALL`  |
| `0x000005A0`               | small trampoline block | XPK LVO trampoline                                      | `EXEC_TRAMPOLINE_XPK_LVO`   |
| `0x00010000`               |              fake base | Fake `exec.library` base                                | `EXEC_FAKE_BASE`            |
| `0x00012000`               |              fake base | Fake `graphics.library` base                           | `GRAPHICS_FAKE_BASE`        |
| `0x00019000`               |              fake base | Fake `intuition.library` base                           | `INTUITION_FAKE_BASE`       |
| `0x0001B000`               |              fake base | Fake `dos.library` base                                 | `DOS_FAKE_BASE`             |
| `0x0001D000`               |              fake base | Fake `utility.library` base                             | `UTILITY_FAKE_BASE`         |
| `0x0001F000`               |              fake base | Fake `locale.library` base                              | `LOCALE_FAKE_BASE`          |
| `0x00020000`               |           locale object | Synthetic locale object                                 | `LOCALE_OBJECT_FAKE_BASE`   |
| `0x00022000`               |              fake base | Fake `timer.device` base                                | `TIMER_FAKE_BASE`           |
| `0x00023000`               |       low-memory start | Heap and low-memory HUNK placement start, above reserved library regions | `HEAP_LOW_BASE` |
| `0x00014000 .. 0x00017FFF` |                 scratch | Host-built strings/tag lists and SetFunction thunks; reusable offsets are defined in the shared header. | `HOST_SCRATCH_BASE`         |
| `0x0007FF00`               |    stack pointer value | Call stack used by XVS bridge calls                     | `EXEC_CALL_SP_XVS`          |
| `0x00080000`               |    stack pointer value | Initial SSP written to vector 0                         | `m68k_embed_init`           |
| `0x000D0000`               |    stack pointer value | utility.library hook call stack                         | `EXEC_CALL_SP_UTILITY_HOOK` |
| `0x000E0000`               |    stack pointer value | AUTOINIT library init call stack                        | `EXEC_CALL_SP_LIBRARY_INIT`  |
| `0x000F0000`               |    stack pointer value | Call stack for non-XVS bridge calls (`XFD/XAD/XPK/EXE`) | `EXEC_CALL_SP_OTHER`        |
| `0x00200000 .. 0x005FFFFF` |                   4 MB | Exec-like emulated heap (`AllocMem`/`FreeMem`)          | `HEAP_BASE`, `HEAP_SIZE`    |
| `0x00600000 ..`            |                dynamic | HUNK-loaded libraries/segments area (grows up)          | `hunk_loader.c`             |
| `0x00900000`               |     dynamic input base | Common file input buffer for flows (`XVS/XFD/XAD/XPK`)  | `EMU_FILE_INPUT_ADDR`       |

## Stack usage

Four primary stack anchors are in use. Bridge call setup uses
`bridge_set_call_context_for_call` and `bridge_resolve_call_sp` to choose a
non-overlapping stack for nested calls, rather than blindly resetting the
outer frame. Invalid, odd, out-of-range, or exhausted stack selections are
rejected before executing the bridge call. This is not instruction-by-instruction
stack-overflow instrumentation for arbitrary guest programs.

Nested stacks use 64 KB windows, with additional tops from `0x000C0000` down to
`0x00090000`, as defined by `BRIDGE_NESTED_STACK_*` in
[bridge_utils.h](../include/bridge_utils.h).

- `EXEC_CALL_SP_XVS = 0x0007FF00`
  - Used by XVS bridge entry points (`bridge_set_call_context(EXEC_CALL_SP_XVS)`).
- `EXEC_CALL_SP_OTHER = 0x000F0000`
  - Used by XFD/XAD/XPK/EXE bridge calls.

Additionally, CPU reset path initializes SSP to `0x00080000`.

- `EXEC_CALL_SP_UTILITY_HOOK = 0x000D0000`
  - Used by nested `utility.library` hook callbacks so they do not collide with XAD scratch/tag buffers near `0x000F0000`.
- `EXEC_CALL_SP_LIBRARY_INIT = 0x000E0000`
  - Used by nested AUTOINIT library initialization so it does not overwrite the caller's active bridge stack.

## Heap and allocations

- With the default 16 MB configuration, the primary heap is `0x00200000 .. 0x005FFFFF`.
- With 1 MB RAM, the heap starts at `HEAP_LOW_BASE` (`0x00023000`) and ends before `EXEC_CALL_SP_XVS`. Both it and low-memory HUNK placement start above the synthetic locale object and the fake `timer.device` vector window, avoiding allocation collisions with reserved objects and vector dispatch.
- `svc_allocmem` allocates from this range.
- Do not shrink `HEAP_SIZE`: XPK BZP2 packing reaches ~`0x0055ED90`, i.e. it needs nearly the whole 4 MB.
- The fallback high-arena path activates only when RAM is configured above 16 MB (`shim_heap_full_reset`); at the default 16 MB it stays disabled.
- Guarded regions protect registered IO buffers during allocation; registration is flow-specific, not an automatic guarantee for every live buffer.

## Library loading (HUNK)

HUNK loader behavior (`load_hunk_library_into_68k`):

- First load cursor starts at page-aligned `HEAP_BASE + HEAP_SIZE` => `0x00600000`.
- Segments are placed contiguously, page-aligned between libraries.
- Each segment has an 8-byte seglist header before data.
- `g_hunk_load_cursor` advances upward after each load.
- Placement is bounded: the normal region stops at `EMU_FILE_INPUT_ADDR` and the low-memory region (`load_*_lowmem`, cursor `HEAP_LOW_BASE`, `0x00023000`) stops at `EXEC_CALL_SP_XVS`. A segment that would cross its ceiling is refused instead of overwriting the next region.
- A declared segment size above `RAM_SIZE / 4` longs is refused before the `* 4` conversion, so the size cannot wrap.

So, dynamically loaded libraries typically occupy:

- Start: around `0x00600000`
- End: grows upward depending on number and size of loaded segments.

## File buffers used by flows

### Common input base

- `EMU_FILE_INPUT_ADDR = 0x00900000`
- Used as primary input staging area in:
  - XVS file scan (`XVS_FILE_SCAN_ADDR`)
  - XFD scan/unpack (`XFD_SCAN_INPUT_ADDR`)
  - XAD scan/unpack (`XAD_INPUT_ADDR`)
  - XPK pack/unpack (`XPK_PACK_INPUT_ADDR`, `XPK_UNPACK_INPUT_ADDR`)

### XPK pack (`xpk pack`, memory transport)

- Input buffer:
  - Start: `0x00900000`
  - Length: input file size
- Output buffer:
  - Start: `align2(0x00900000 + input_size + 0x1000)`
  - Capacity: `input_size + input_size/32 + 65536`

### XPK unpack (`xpk unpack`, memory transport)

- Input buffer:
  - Start: `0x00900000`
  - Length: packed file size
- Output buffer:
  - Start: `align2(0x00900000 + input_size + 0x1000)`
  - Capacity: `usable_limit - out_ptr`

### XPK bench (`xpk bench`)

Memory layout in one run:

- `pack_in_ptr = 0x00900000`
- `pack_out_ptr = align2(pack_in_ptr + host_size + 0x1000)`
- `pack_out_capacity = host_size + host_size/32 + 65536`
- `unpack_out_ptr = align2(pack_out_ptr + pack_out_capacity + 0x1000)`
- `unpack_out_capacity = usable_limit - unpack_out_ptr`

This allows pack and unpack verification in one memory session, subject to the
configured RAM limit and pointer-range validation.

### XFD/XAD/XVS scan paths

- XFD and XAD also stage input at `0x00900000`.
- XFD decrunch target typically starts at `source_ptr + source_len + 0x1000`.
- XVS scans the bootblock and sectors in place inside the staged image at `EMU_FILE_INPUT_ADDR`. Note `BOOTBLOCK_ADDR` (`0x000A0000`) is currently unreferenced by any source file.

## Practical headroom

With the default 16 MB host allocation, the usable-memory limit is `0x01000000`
(exclusive), not `0x00A00000`. The highest accepted buffer address is therefore
`0x00FFFFFF`, subject to the requested buffer length and registered guards.

- Non-XVS call stack anchor: `0x000F0000`
- Common IO staging starts at `0x00900000`
- Libraries start around `0x00600000`

So the hottest dynamic pressure points are:

- Library growth upward from `0x00600000`
- IO buffers starting from `0x00900000`
- Large unpack outputs extending toward the configured RAM limit

These regions are dynamic and can approach each other for large inputs or many
loaded segments. The current validation rules are those described above, not a
complete model of physical Amiga RAM and hardware address decoding.
