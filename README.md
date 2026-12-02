# AmiLibGate

![AmiLibGate](logo.jpg)

`ami-lib-gate` runs native AmigaOS/68k libraries on Windows and Linux. It uses
those libraries to identify, scan, unpack, and decrunch Amiga files and disk images.

![Language: C](https://img.shields.io/badge/C-00599C?style=flat-square&logo=c&logoColor=white) [![License: MIT](https://img.shields.io/badge/License-MIT-2E7D32?style=flat-square)](LICENSE) [![Windows binaries, Linux source](https://img.shields.io/badge/Windows%20binaries%20%7C%20Linux%20source-555555?style=flat-square)](docs/BUILD.md)

## Features

- Scan files, disk images, and nested archives with `xvs.library`.
- Identify, unpack, or decrunch content with the installed XAD, XFD, XPK, and identification libraries.
- Scan multiple inputs in parallel on Windows.

## Usage

See the [CLI reference](docs/USAGE.md) for command options and examples.

### Download and requirements

Download executables from this repository's **Releases** page. Most compatible with older processors is `ami-lib-gate.exe` (x64, SSE2 baseline). If you have a modern processor supporting newer instruction sets, you may choose the corresponding optimized variant. The win32 variant requires SSE2.
Optional `-upx` executables are compressed copies of the corresponding variants.
The release checksum manifest covers the ZIPs.

The release downloads require Windows. For a native Debian/WSL build, see the
[Linux build and smoke checks](docs/BUILD.md#native-linux-development-build).
Amiga libraries must be installed separately for
library-based commands; no Amiga ROM is required.

### Install Amiga libraries

> [!IMPORTANT]
> Release packages do not include Amiga libraries. Install the libraries
> required by the commands you plan to use before running the examples below.

Create this layout beside the downloaded executable. Install only the libraries
needed by your commands; install the full set for combined identification and
nested scanning. Entries below are files to obtain separately, not bundled data.

```text
ami-lib-gate.exe
assigns.ini
amiga/
	libs/
		xvs.library
		xadmaster.library
		xfdmaster.library
		xpkmaster.library
		FileID.library
		Idm.library
		xad/
			LZX                    (example external XAD client)
			...                    (other clients from the XAD archive)
		xfd/
			ByteKillerData          (example external XFD decruncher)
			...                    (other decrunchers from the XFD archive)
		compressors/
			xpkSQSH.library         (example XPK packer)
			...                    (other xpk*.library packers)
	T/                         (writable temporary directory)
	c/                         (optional programs for the exe command)
	l/                         (optional guest handlers)
	s/                         (optional guest scripts)
amiga_020/                   (optional 68020+ library overrides)
	libs/
		Idm.library
		xpkmaster.library
		xadmaster.library      (if installing the 68020 XAD variant)
		xad/
			...                (68020-compatible external XAD clients)
		compressors/
			xpkSQSH.library    (68020+ variant, where available)
			...                (other 68020+ XPK packers)
```

Download archives below, extract them with an LHA-capable
tool, and copy the indicated files into the layout above. Do not use OS4/PPC
or AROS builds.

| Command | Download | Copy into `amiga/` (68020+ overrides noted) |
| --- | --- | --- |
| `xvs` | [xvslibrary.lha](https://aminet.net/package/util/virus/xvslibrary) | `xvs/libs/xvs.library` to `libs/xvs.library` (version 33 or newer) |
| `xad` | [xadmaster000.lha](https://aminet.net/package/util/arc/xadmaster000) | `xad/Libs/xadmaster.library` and `xad/Libs/xad/` to `libs/` |
| `xad` (68020+) | [xadmaster020.lha](https://aminet.net/package/util/arc/xadmaster020) | `xad/Libs/xadmaster.library` and `xad/Libs/xad/` to `amiga_020/libs/`; use `--cpu 68020`, `68030` or `68040` |
| `xfd` | [xfdmaster.lha](https://aminet.net/package/util/pack/xfdmaster) | `xfd_User/Libs/xfdmaster.library` and `xfd_User/Libs/xfd/` to `libs/` |
| `xpk` | [xpk_User.lha](https://aminet.net/package/util/pack/xpk_User) | `xpk_User/Libs/xpkmaster.library` and `xpk_User/Libs/compressors/` to `libs/` |
| `fileid` | [FIDLib80.lha](https://aminet.net/package/util/libs/FIDLib80) | `FileID_Library/libs/FileID.library` to `libs/FileID.library` |
| `idm` / `id` | [GetType.lha](https://aminet.net/package/util/dir/GetType) | `GetType/Libs/Idm.library` to `libs/Idm.library`; the archive also includes `FileID.library` |

Optional XPK updates: [Cholok's xpklibs.lzx](http://wt.exotica.org.uk/files/test/xpklibs.lzx)
contains reworked, fixed, optimized and updated XPK sublibraries dated
15 December 2013 ([source page](http://wt.exotica.org.uk/test.html)). This
supplements the XPK installation above; follow the archive's documentation,
CPU requirements and license terms when replacing compressor libraries.

`id scan` combines **Idm, FileID, XFD, XAD and XPK**; there is no `id.library`
to install. XVS nested scanning also uses XFD/XAD/XPK as needed. A master
library alone does not provide all external clients or packing methods.
Additional clients may have their own dependencies and license terms.

The default Amiga root is the `amiga/` directory beside the executable.
Use `--amiga <directory>` to select another installation. `assigns.ini` maps
`LIBS:` to `libs`, `C:` to `c`, and `T:`, `ENV:` and `ENVARC:` to `T` under
that root; keep it beside the executable. Create `amiga/T/` and make it writable.

Start with the 68000 library variants in `amiga/libs/`. Optional CPU-specific
files belong in the sibling `amiga_020/libs/` tree. With `--cpu 68020`, `68030`
or `68040`, the library loader tries these overrides before the standard
library path; keep the base installation for libraries without an override.
Changing the CPU does not install any files. XAD's 68020 build is listed above; XPK's
`Libs_68020+` directory supplies optimized packers. Preserve their `xad/` and
`compressors/` subdirectories when copying into `amiga_020/libs/`.
Not every third-party library or client is guaranteed to work with the emulated
AmigaOS API. Recognition and decrunching are performed by the emulated libraries,
not host-side filename or signature guesses.

See the [XPK/XFD/XAD format catalog](docs/SUPPORTED-FORMATS.md) for the complete
lists reported by the reference installation, library versions and capabilities.
Your installed versions and plugins determine which entries are available.

### XVS quick examples

Use your own input files. In PowerShell, prefix the executable with `./`:

```powershell
./ami-lib-gate.exe --version
./ami-lib-gate.exe xvs list
./ami-lib-gate.exe xvs scan "disks/*.adf" --recursive --brief --summary
./ami-lib-gate.exe xvs scan archives --deep --depth 3 --jobs 4
./ami-lib-gate.exe id scan sample.bin --amiga ./amiga --cpu 68020
```

## Screenshots

![AmiLibGate command-line help](docs/screenshots/ami-lib-gate.webp)

*&#128247; Command-line help*

## Notes

Exit codes: `0` success, `1` runtime failure, `2` invalid arguments, `3` virus
detected by XVS. Repair modifies files: work on backups, not your only copy.

## References

- [CLI reference](docs/USAGE.md) and [supported formats](docs/SUPPORTED-FORMATS.md).
- [Build and test guide](docs/BUILD.md) for Windows and Linux.

## Credits & AI Disclosure

[![Polish Amiga Floppy Preservation Group](docs/userbar-blue.png)](https://www.pafpg.pl)

Vibe-coded by ZeeWolf of Polish Amiga Floppy Preservation Group in 2026. The codebase was generated with AI assistance (GPT-5.3-Codex, GPT-5.4, Claude Sonnet 4.6) and reviewed and tested by ZeeWolf.

## License

AmiLibGate is licensed under the MIT License. See [LICENSE](LICENSE) and
[THIRD-PARTY-NOTICES.md](docs/THIRD-PARTY-NOTICES.md) for bundled dependencies,
including the separately licensed optional MEMWATCH build.
