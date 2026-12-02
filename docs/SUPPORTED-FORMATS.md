# XPK, XFD and XAD Format Catalog

Snapshot of entries reported by the installed Amiga libraries running in the
emulated 68k runtime. This is not a guarantee that every listed format or
operation works: recognition, extraction and packing depend on the input,
library version, installed plugins and implemented AmigaOS calls.
No guest binaries or sample data are included in this document.

See [installation instructions](../README.md#install-amiga-libraries).
To list your own installation, run `ami-lib-gate xpk list`, `xfd list` or
`xad list` with `--amiga <directory>`. To regenerate this snapshot:

```powershell
./scripts/generate_format_catalog.ps1 -Binary ./ami-lib-gate.exe -AmigaDir ./amiga
```

## XPK

Library: `xpkmaster 5.2`. Reported entries: **23**.

Method IDs and descriptions returned by XPK sublibraries. Not all methods support both packing and unpacking.

```text
| Id     | Name                           | Desc.                                                                        |
|--------+--------------------------------+------------------------------------------------------------------------------|
| ACCA   | AndrÃ©'s Code Compression V1.0 | Fast and efficient packer, similar to RDCN, but better ratio                 |
| BLZW   | Bryan's turbo-charged LZW      | Fast compression and decompression, ratio much like 'compress' or 'zoo'      |
| CBR0   | Cmp Byte Run 0 Packer V1.0     | fast and simple compression of data containing many repeating equal bytes    |
| DLTA   | DELTA v0.1                     | DELTA-Encryption Routines © 1992 Stephan Fuhrmann                           |
| DUKE   | Duke                           | NUKE with a delta preprocessor                                               |
| ENCO   | Encoder 0.1                    | Totally unsafe encryption                                                    |
| FAST   | FAST alias WOOP or LZRW++      | LZ77-family, windowsize: 4095, no quotecount, 2 streams                      |
| FRLE   | Fast Run Length Encoder 1.0    | Cache-optimized RLE.                                                         |
| GZIP   | GZIP 68000 Version 1.0         | LZ77 class packer with hashing and dynamic Huffman coding                    |
| HFMN   | dyn. Huffman 000+ Version 1.36 | fast dynamic Huffman compression/decompression.                              |
| HUFF   | Huffman                        | Dynamic huffman crunch algorithm, cache optimized byte decrunch algorithm    |
| IMPL   | Turbo Implode 1.0              | A well-known compressor with dynamic compression modes                       |
| MASH   | MASH.000 V1.98, good packer    | WindowSize: 32KB, 2 mixed streams  Dynamic Buffer Allocation                 |
| NONE   | NoPacker                       | A dummy library that does no compression                                     |
| NUKE   | Nuke                           | A relatively efficient packer that unpacks very quickly                      |
| RAKE   | RAKE 68000 Version 1.7         | fast & good compression/decompression                                        |
| RDCN   | Ross Data Compression v3.1     | Very fast but yet efficient packer                                           |
| RLEN   | Run Length                     | Fast and simple compression usable for simple data                           |
| SASC   | ASC with delta preprocessor    | compressor using sliding window dictionary followed by arithmetic coder      |
| SGSC   | HSC with delta preprocessor    | compressor based on finite context model and arithmetic coder                |
| SHRI   | Shrink 2.2                     | Shrink  slow compressor with excellent compressionrate                       |
| SMPL   | Sample packer 1.0              | Dynamic huffman crunch algorithm with delta precoding                        |
| SQSH   | Squash 1.10                    | LZ based cruncher; special algorithms for 8 bit sound data; fast decrunching |
```

## XFD

Library: `xfdmaster 39.15`. Reported entries: **299**.

Each row is an XFD slave, not necessarily a unique format. Rec/Dec indicate recognition/decrunch support for buffers or segments; + means available, - means absent.

```text
| Name                                                      | Rec | Dec | Rec | Dec | Type    | Features                             |
|                                                           | buf | buf | seg | seg |         |                                      |
|-----------------------------------------------------------+-----+-----+-----+-----+---------+--------------------------------------|
| (0815) and (D815) Data Cruncher                           | +   | +   | +   | +   | data    | target-length, user-target, external |
| (ACE!) Data Cruncher                                      | +   | +   | -   | -   | data    | target-length, user-target, external |
| (Ace?) Data Cruncher                                      | +   | +   | -   | -   | data    | external                             |
| (ArcD) Data Cruncher                                      | +   | +   | -   | -   | data    | external                             |
| (arcD) Data Cruncher                                      | +   | +   | -   | -   | data    | external                             |
| (ArcR) Data Cruncher                                      | +   | +   | -   | -   | data    | external                             |
| (CoMp) Data Cruncher                                      | +   | +   | +   | +   | data    | target-length, user-target, external |
| (CP) Data Cruncher                                        | +   | +   | +   | +   | data    | target-length, user-target, external |
| (CPic) Data Cruncher                                      | +   | +   | -   | -   | data    | target-length, user-target, external |
| (CRND) Data Cruncher                                      | +   | +   | -   | -   | data    | target-length, user-target, external |
| (CRUN) Data Cruncher                                      | +   | +   | -   | -   | data    | target-length, user-target, external |
| (CSFX) Data Cruncher                                      | +   | +   | -   | -   | data    | external                             |
| (DHp2) Data Cruncher                                      | +   | +   | -   | -   | data    | external                             |
| (Dtpk) Data Cruncher                                      | +   | +   | -   | -   | data    | external                             |
| (FIRE) Cruncher                                           | +   | +   | +   | +   | data    | target-length, user-target, external |
| (FUNGUS) Data Cruncher                                    | +   | +   | -   | -   | data    | external                             |
| (GK90) Data Cruncher                                      | +   | +   | -   | -   | data    | external                             |
| (GP) Data Cruncher                                        | +   | +   | +   | +   | data    | target-length, user-target, external |
| (HUF#) Data Cruncher                                      | +   | +   | -   | -   | data    | external                             |
| (HUFF) Data Cruncher                                      | +   | +   | -   | -   | data    | external                             |
| (JR) Data Cruncher                                        | +   | +   | -   | -   | data    | target-length, user-target, external |
| (LPAK) Data Cruncher                                      | +   | +   | -   | -   | data    | target-length, user-target, external |
| (LZDA) Data Cruncher                                      | +   | +   | -   | -   | data    | external                             |
| (LZSS) Data Cruncher                                      | +   | +   | -   | -   | data    | external                             |
| (MASM) Data Cruncher                                      | +   | +   | -   | -   | data    | external                             |
| (MASS) Data Cruncher                                      | +   | +   | -   | -   | data    | external                             |
| (MDCS) Data Cruncher                                      | +   | +   | -   | -   | data    | external                             |
| (MMCMP) Data Cruncher                                     | +   | +   | -   | -   | data    | target-length, user-target, external |
| (MTP1) Data Cruncher                                      | +   | +   | -   | -   | data    | external                             |
| (MTPS) Data Cruncher                                      | +   | +   | -   | -   | data    | external                             |
| (NJMP) Data Cruncher                                      | +   | +   | -   | -   | data    | external                             |
| (Pac.Pic.) Data Cruncher                                  | +   | +   | -   | -   | data    | target-length, user-target, external |
| (pack) Data Cruncher                                      | +   | +   | -   | -   | data    | target-length, user-target, external |
| (PaK0) Data Cruncher                                      | +   | +   | -   | -   | data    | external                             |
| (PCR4) Data Cruncher                                      | +   | +   | -   | -   | data    | external                             |
| (RLE) Data Cruncher                                       | +   | +   | +   | +   | data    | target-length, user-target, external |
| (SPv3) Data Cruncher                                      | +   | +   | +   | +   | data    | target-length, user-target, external |
| (SZDD) Microsoft Data Cruncher                            | +   | +   | -   | -   | data    | target-length, user-target, external |
| (Vic2) Data Cruncher                                      | +   | +   | -   | -   | data    | external                             |
| (Vice) Data Cruncher                                      | +   | +   | -   | -   | data    | target-length, user-target, external |
| (XP10) Data Cruncher                                      | +   | +   | +   | +   | data    | target-length, user-target, external |
| (xVdg) Data Cruncher                                      | +   | +   | -   | -   | data    | target-length, user-target, external |
| 4Get It! Encryptor                                        | +   | +   | -   | -   | reloc   | external                             |
| Action Replay II (ARPF) Data Cruncher                     | +   | +   | -   | -   | data    | target-length, user-target, external |
| Action Replay III (ARP3) Data Cruncher                    | +   | +   | -   | -   | data    | target-length, user-target, external |
| AddressHead                                               | +   | +   | -   | -   | addr    | external                             |
| Alcatraz (ALC0) Data Cruncher                             | +   | +   | -   | -   | data    | external                             |
| AMOS Compiler Cruncher                                    | +   | +   | -   | -   | reloc   | external                             |
| ANC Cruncher                                              | +   | +   | +   | +   | data    | -                                    |
| Andromeda ($B6B2AFCB) Data Cruncher                       | +   | +   | -   | -   | data    | target-length, user-target, external |
| Atomik (ATM4) Cruncher 3.4                                | +   | +   | -   | -   | data    | target-length, user-target, external |
| Atomik (ATOM) Cruncher 3.3                                | +   | +   | +   | +   | data    | target-length, user-target, external |
| B9AB/C9AC Data Cruncher                                   | +   | +   | +   | +   | data    | target-length, user-target, external |
| BHC2 Data                                                 | +   | +   | +   | +   | data    | target-length, user-target, external |
| BHC3 Data                                                 | +   | +   | +   | +   | data    | target-length, user-target, external |
| BHC3 Relocatable                                          | +   | +   | -   | -   | reloc   | target-length, user-target, external |
| BOND Cruncher                                             | +   | +   | -   | -   | data    | -                                    |
| BRLE Image Compressor                                     | +   | +   | -   | -   | data    | target-length, user-target, external |
| ByteKiller 1.3                                            | +   | +   | -   | -   | addr    | -                                    |
| ByteKiller 2.0                                            | +   | +   | -   | -   | addr    | -                                    |
| ByteKiller 3.0                                            | +   | +   | -   | -   | addr    | -                                    |
| ByteKiller 97                                             | +   | +   | -   | -   | addr    | -                                    |
| ByteKiller BW Data                                        | +   | +   | +   | +   | data    | target-length, user-target, external |
| ByteKiller Data                                           | +   | +   | +   | +   | data    | target-length, user-target, external |
| ByteKiller EOF Data                                       | +   | +   | -   | -   | data    | target-length, user-target, external |
| ByteKiller Pro Data                                       | +   | +   | +   | +   | data    | target-length, user-target, external |
| ByteKillerPro 1.0                                         | +   | +   | -   | -   | addr    | -                                    |
| ByteKillerPro 1.0 Pro                                     | +   | +   | -   | -   | addr    | -                                    |
| CFP 1.35/1.36                                             | +   | +   | -   | -   | reloc   | -                                    |
| Chryseis Cruncher 0.9                                     | +   | +   | +   | +   | reloc   | relocation-mode                      |
| CMP1 Cruncher                                             | +   | +   | -   | -   | data    | external                             |
| CNC data cruncher                                         | +   | +   | -   | -   | data    | target-length, user-target, external |
| Crunch 1.3                                                | +   | +   | -   | -   | reloc   | external                             |
| Crunch 1.3 Data                                           | +   | +   | +   | +   | data    | target-length, user-target, external |
| Crunch 1.3 Seg                                            | +   | +   | -   | -   | reloc   | external                             |
| Crunch Master 1.0                                         | +   | +   | -   | -   | addr    | -                                    |
| Crunch-O-Matic 1.0                                        | +   | +   | -   | -   | reloc   | external                             |
| Crunch-O-Matic 1.0 Data                                   | +   | +   | -   | -   | data    | external                             |
| Crunch-O-Matic 1.0 IFF                                    | +   | +   | -   | -   | data    | external                             |
| Crunch-O-Matic 1.0 Module                                 | +   | +   | -   | -   | data    | external                             |
| Crunch-O-Matic 1.0 Text                                   | +   | +   | -   | -   | data    | external                             |
| CRUNCH2A data cruncher                                    | +   | +   | +   | +   | data    | target-length, user-target, external |
| CrunchMania Addr                                          | +   | +   | -   | -   | addr    | -                                    |
| CrunchMania Data                                          | +   | +   | +   | +   | data    | target-length, user-target           |
| CrunchMania Encrypted Data                                | +   | +   | +   | +   | data    | password, target-length, user-target |
| CrunchMania Library                                       | +   | +   | +   | +   | reloc   | relocation-mode                      |
| CrunchMania Normal                                        | +   | +   | +   | +   | reloc   | relocation-mode                      |
| CrunchMania Simple                                        | +   | +   | +   | +   | reloc   | relocation-mode                      |
| CrunchyDat 1.0                                            | +   | +   | +   | +   | reloc   | relocation-mode                      |
| Damage Cruncher                                           | +   | +   | -   | -   | data    | target-length, user-target, external |
| DefJam Cruncher 3.2                                       | +   | +   | -   | -   | addr    | -                                    |
| DefJam Cruncher 3.2 Pro                                   | +   | +   | -   | -   | addr    | -                                    |
| DefJam Cruncher 3.2T                                      | +   | +   | -   | -   | addr    | -                                    |
| Deluxe Cruncher 1.0/2.0                                   | +   | +   | -   | -   | addr    | -                                    |
| Deluxe Cruncher 3.0                                       | +   | +   | -   | -   | addr    | -                                    |
| DII's PicRun Converter                                    | +   | +   | -   | -   | data    | external                             |
| DiskMaster II Pack Data                                   | +   | +   | -   | -   | data    | target-length, user-target, external |
| Double Action 1.0                                         | +   | +   | -   | -   | addr    | -                                    |
| DragPack 1.0                                              | +   | +   | +   | +   | reloc   | relocation-mode                      |
| DragPack 2.52                                             | +   | +   | +   | +   | reloc   | relocation-mode                      |
| DragPack 2.52 Data                                        | +   | +   | +   | +   | data    | target-length, user-target           |
| DSC3 data cruncher                                        | +   | +   | -   | -   | data    | target-length, user-target, external |
| Dune data cruncher                                        | +   | +   | +   | +   | data    | target-length, user-target, external |
| EasyAdverter                                              | +   | +   | -   | -   | reloc   | external                             |
| EasyReqtool                                               | +   | +   | -   | -   | reloc   | external                             |
| EDP1 data cruncher                                        | +   | +   | -   | -   | data    | target-length, user-target, external |
| Eldritch The Cat (CATC) data cruncher                     | +   | +   | +   | +   | data    | target-length, user-target, external |
| ExecRexx                                                  | +   | +   | -   | -   | data    | target-length, user-target, external |
| Exploder Style Data File                                  | +   | +   | -   | -   | data    | target-length, user-target, external |
| FCG 1.0                                                   | +   | +   | -   | -   | addr    | -                                    |
| FileShield 1.0                                            | +   | +   | -   | -   | reloc   | external                             |
| FileShield 1.x                                            | +   | +   | -   | -   | reloc   | external                             |
| FlashSpeed 1.0                                            | +   | +   | -   | -   | addr    | -                                    |
| FreewaY 0.7                                               | +   | +   | -   | -   | addr    | -                                    |
| GNU Packer 1.2                                            | +   | +   | -   | -   | addr    | -                                    |
| GNU Packer 1.2 Data                                       | +   | +   | +   | +   | data    | target-length, user-target           |
| GNU Packer 1.2 Seg                                        | +   | +   | -   | -   | addr    | -                                    |
| Grants Computing (GC!2) Data                              | +   | +   | +   | +   | data    | target-length, user-target, external |
| Grants Computing (GC!3)                                   | +   | +   | -   | -   | reloc   | external                             |
| Grants Computing (GC!3) Data                              | +   | +   | +   | +   | data    | target-length, user-target, external |
| GuidePacker Phaze 1 Data                                  | +   | +   | -   | -   | data    | target-length, user-target, external |
| GuidePacker Phaze 2 Data                                  | +   | +   | +   | +   | data    | target-length, user-target, external |
| GZip                                                      | +   | +   | -   | -   | data    | external                             |
| High Pressure Cruncher                                    | +   | +   | -   | -   | addr    | -                                    |
| HQC Compressor 1.00                                       | +   | +   | -   | -   | addr    | -                                    |
| HQC Cruncher 2.0                                          | +   | +   | +   | +   | reloc   | relocation-mode                      |
| IAM Packer 1.0 (ATM5)                                     | +   | +   | +   | +   | reloc   | relocation-mode                      |
| IAM Packer 1.0 (ATM5) Data                                | +   | +   | +   | +   | data    | target-length, user-target           |
| IAM Packer 1.0 (ICE!)                                     | +   | +   | +   | +   | reloc   | relocation-mode                      |
| IAM Packer 1.0 (ICE!) Data                                | +   | +   | +   | +   | data    | target-length, user-target           |
| IFF-HUFF data cruncher                                    | +   | +   | -   | -   | data    | target-length, user-target, external |
| Il Scuro/Defjam Compacted                                 | +   | +   | -   | -   | addr    | external                             |
| Imploder                                                  | +   | +   | +   | +   | reloc   | relocation-mode                      |
| Imploder Clone                                            | +   | +   | -   | -   | reloc   | external                             |
| Imploder Data                                             | +   | +   | +   | +   | data    | target-length, user-target           |
| Imploder Library                                          | +   | +   | +   | +   | reloc   | relocation-mode                      |
| Imploder Overlayed                                        | +   | +   | +   | +   | reloc   | relocation-mode                      |
| InBoot exeboot                                            | +   | +   | -   | -   | reloc   | external                             |
| Infogrames Data Packer                                    | +   | +   | +   | +   | data    | target-length, user-target, external |
| ISC1.5 Bitstream (Pass3)                                  | +   | +   | -   | -   | addr    | -                                    |
| ISC1.5 Comparer  (Pass2)                                  | +   | +   | -   | -   | addr    | -                                    |
| ISC1.5 Normal    (Pass1)                                  | +   | +   | -   | -   | addr    | -                                    |
| JamPacker LZH Data                                        | +   | +   | +   | +   | data    | target-length, user-target, external |
| JamPacker LZW Data                                        | +   | +   | +   | +   | data    | target-length, user-target, external |
| JekPacker Data                                            | +   | +   | -   | -   | data    | target-length, user-target, external |
| JekPacker no EOR Data                                     | +   | +   | -   | -   | data    | target-length, user-target, external |
| LeCrunch                                                  | +   | +   | -   | -   | reloc   | external                             |
| LeCrunch Data                                             | +   | +   | +   | +   | data    | target-length, user-target, external |
| LhEncode LhLib Data                                       | +   | +   | -   | -   | data    | target-length, user-target, external |
| LightPack 1.5                                             | +   | +   | +   | +   | data    | target-length, user-target           |
| LOB's FILE-COMPRESSOR v3.70                               | +   | +   | -   | -   | data    | target-length, user-target, external |
| LZ Warp Huffmann (LZWH)                                   | +   | +   | -   | -   | data    | external                             |
| LZW (compress.library)                                    | +   | +   | -   | -   | data    | target-length, user-target, external |
| Magnetic Fields data cruncher (SA - anim mode 1)          | +   | +   | -   | -   | data    | target-length, user-target, external |
| Magnetic Fields data cruncher (SA - anim mode 2)          | +   | +   | -   | -   | data    | target-length, user-target, external |
| Magnetic Fields data cruncher (SA - anim mode 3)          | +   | +   | -   | -   | data    | target-length, user-target, external |
| Magnetic Fields data cruncher (SC - colours picture mode) | +   | +   | -   | -   | data    | target-length, user-target, external |
| Magnetic Fields data cruncher (SF - data file mode)       | +   | +   | -   | -   | data    | target-length, user-target, external |
| Magnetic Fields data cruncher (SP - picture mode)         | +   | +   | -   | -   | data    | target-length, user-target, external |
| Magnetic Fields data cruncher (SQ - sample mode)          | +   | +   | -   | -   | data    | target-length, user-target, external |
| Master Cruncher 3.0                                       | +   | +   | +   | +   | reloc   | relocation-mode                      |
| Master Cruncher 3.0 Addr                                  | +   | +   | -   | -   | addr    | -                                    |
| Master Cruncher 3.0 Data                                  | +   | +   | +   | +   | data    | target-length, user-target           |
| MaxPacker 1.2                                             | +   | +   | -   | -   | addr    | -                                    |
| Mega Cruncher 1.0                                         | +   | +   | -   | -   | addr    | -                                    |
| Mega Cruncher 1.2                                         | +   | +   | -   | -   | addr    | -                                    |
| Mega Cruncher Obj                                         | +   | +   | +   | +   | reloc   | relocation-mode                      |
| MentalImage Packer                                        | +   | +   | +   | +   | data    | target-length, user-target, external |
| modCRUSHER Mode 0 Data                                    | +   | +   | -   | -   | data    | target-length, user-target, external |
| modCRUSHER Mode 1-4 Data                                  | +   | +   | -   | -   | data    | target-length, user-target, external |
| NiteTimeGames data cruncher                               | +   | +   | -   | -   | data    | target-length, user-target, external |
| Old ProPack (RNC)                                         | +   | +   | +   | +   | reloc   | -                                    |
| PACK Data (Pepsi Game)                                    | +   | +   | -   | -   | data    | target-length, user-target, external |
| Pack-Ice 1.13 Data                                        | +   | +   | -   | -   | data    | target-length, user-target, external |
| Pack-Ice 2.11 Data                                        | +   | +   | +   | +   | data    | target-length, user-target, external |
| Pack-Ice 2.20 Data                                        | +   | +   | -   | -   | data    | target-length, user-target, external |
| PackIt 1.0                                                | +   | +   | +   | +   | reloc   | relocation-mode                      |
| PackIt 1.0 Data                                           | +   | +   | +   | +   | data    | target-length, user-target           |
| PAL! Data Cruncher                                        | +   | +   | +   | +   | data    | target-length, user-target, external |
| PCompress FALH Data                                       | +   | +   | +   | +   | data    | target-length, user-target           |
| PCompress HILH Data                                       | +   | +   | +   | +   | data    | target-length, user-target           |
| PCompress LH Data                                         | +   | +   | -   | -   | data    | target-length, user-target, external |
| PK-Protector 2.00                                         | +   | +   | -   | -   | reloc   | -                                    |
| PMC Normal                                                | +   | +   | +   | +   | data    | target-length, user-target           |
| PMC Sample                                                | +   | +   | +   | +   | data    | target-length, user-target           |
| PowerPacker 2.0                                           | +   | +   | +   | +   | reloc   | relocation-mode                      |
| PowerPacker 2.3                                           | +   | +   | +   | +   | reloc   | relocation-mode                      |
| PowerPacker 3.0                                           | +   | +   | +   | +   | reloc   | relocation-mode                      |
| PowerPacker 3.0 Encrypted                                 | +   | +   | +   | +   | reloc   | password, relocation-mode            |
| PowerPacker 3.0 Overlayed                                 | +   | +   | +   | +   | reloc   | relocation-mode                      |
| PowerPacker 4.0                                           | +   | +   | +   | +   | reloc   | relocation-mode                      |
| PowerPacker 4.0 Encrypted                                 | +   | +   | +   | +   | reloc   | password, relocation-mode            |
| PowerPacker 4.0 Library                                   | +   | +   | +   | +   | reloc   | relocation-mode                      |
| PowerPacker 4.0 Overlayed                                 | +   | +   | +   | +   | reloc   | relocation-mode                      |
| PowerPacker Data                                          | +   | +   | +   | +   | data    | target-length, user-target           |
| PowerPacker data cruncher (sample mode)                   | +   | +   | -   | -   | data    | target-length, user-target, external |
| PowerPacker Encrypted Data                                | +   | +   | +   | +   | data    | password                             |
| PowerPacker LoadSeg                                       | +   | +   | +   | +   | data    | -                                    |
| PowerPacker Patch 1.0                                     | +   | +   | +   | +   | reloc   | relocation-mode                      |
| PP 4.0 Library Encrypted                                  | +   | +   | +   | +   | reloc   | password, relocation-mode            |
| PP 4.0 Library Overlayed                                  | +   | +   | +   | +   | reloc   | relocation-mode                      |
| PPbk (PP20-Clone)                                         | +   | +   | +   | +   | data    | target-length, user-target           |
| ProPack (RNC)                                             | +   | +   | +   | +   | reloc   | relocation-mode                      |
| ProPack (RNC) Data                                        | +   | +   | +   | +   | data    | target-length, user-target           |
| ProPack (RNC) Data Key                                    | +   | +   | +   | +   | data    | key16, target-length, user-target    |
| Pseudo Packer 1.0                                         | +   | +   | -   | -   | addr    | external                             |
| Quick PowerPacker 1.0                                     | +   | +   | +   | +   | reloc   | relocation-mode                      |
| ReloKit 1.0                                               | +   | +   | +   | +   | reloc   | relocation-mode                      |
| RexxMasher                                                | +   | +   | -   | -   | data    | target-length, user-target, external |
| RMS-More 1.6 encoded                                      | +   | +   | -   | -   | data    | external                             |
| RMS-More 1.6 encoded PP20                                 | +   | +   | -   | -   | data    | external                             |
| RPck data cruncher                                        | +   | +   | -   | -   | data    | target-length, user-target, external |
| RSI Cruncher 1.4                                          | +   | +   | -   | -   | addr    | -                                    |
| S-Anim5                                                   | +   | +   | -   | -   | data    | target-length, user-target, external |
| S-Exec Cruncher                                           | +   | +   | -   | -   | reloc   | target-length, user-target, external |
| S-Pic                                                     | +   | +   | -   | -   | data    | target-length, user-target, external |
| S-Text                                                    | +   | +   | -   | -   | data    | target-length, user-target, external |
| ShellScript Exe                                           | +   | +   | -   | -   | data    | target-length, user-target, external |
| SiCr Cruncher                                             | +   | +   | +   | +   | data    | target-length, external              |
| Silmarils Data Cruncher                                   | +   | +   | -   | -   | data    | target-length, user-target, external |
| SMF Compacker                                             | +   | +   | -   | -   | addr    | -                                    |
| SOS Executable (Sanity-Operating-System)                  | +   | +   | -   | -   | data    | external                             |
| SoundTracker Packed Song                                  | +   | +   | +   | +   | data    | target-length, user-target           |
| Spike Cruncher                                            | +   | +   | +   | +   | reloc   | relocation-mode                      |
| SQ Data                                                   | +   | +   | -   | -   | data    | target-length, external              |
| SSUR Cruncher                                             | +   | +   | -   | -   | data    | external                             |
| ST Cruncher 1.0                                           | +   | +   | -   | -   | data    | -                                    |
| ST Cruncher 1.0 Data                                      | +   | +   | +   | +   | data    | target-length, user-target           |
| Stefan Boberg's LhA3 Converter                            | +   | +   | +   | +   | data    | target-length, user-target, external |
| StoneCracker 2.70                                         | +   | +   | -   | -   | addr    | -                                    |
| StoneCracker 2.70 Pro                                     | +   | +   | -   | -   | addr    | -                                    |
| StoneCracker 2.92                                         | +   | +   | -   | -   | addr    | -                                    |
| StoneCracker 2.92 Data                                    | +   | +   | -   | -   | data    | target-length, user-target           |
| StoneCracker 2.99                                         | +   | +   | -   | -   | addr    | -                                    |
| StoneCracker 2.99b                                        | +   | +   | -   | -   | addr    | -                                    |
| StoneCracker 2.99d                                        | +   | +   | -   | -   | addr    | -                                    |
| StoneCracker 3.00                                         | +   | +   | -   | -   | addr    | -                                    |
| StoneCracker 3.00 Data                                    | +   | +   | +   | +   | data    | target-length, user-target           |
| StoneCracker 3.10                                         | +   | +   | -   | -   | addr    | -                                    |
| StoneCracker 3.10 Data                                    | +   | +   | +   | +   | data    | target-length, user-target           |
| StoneCracker 3.11                                         | +   | +   | -   | -   | addr    | -                                    |
| StoneCracker 4.00                                         | +   | +   | +   | +   | reloc   | relocation-mode                      |
| StoneCracker 4.00 Data                                    | +   | +   | +   | +   | data    | target-length, user-target           |
| StoneCracker 4.01                                         | +   | +   | +   | +   | reloc   | relocation-mode                      |
| StoneCracker 4.01 Addr                                    | +   | +   | -   | -   | addr    | -                                    |
| StoneCracker 4.01 Data                                    | +   | +   | +   | +   | data    | target-length, user-target           |
| StoneCracker 4.01ß Addr                                   | +   | +   | -   | -   | addr    | -                                    |
| StoneCracker 4.03                                         | +   | +   | +   | +   | reloc   | relocation-mode                      |
| StoneCracker 4.03 Data                                    | +   | +   | +   | +   | data    | target-length, user-target           |
| StoneCracker 4.04                                         | +   | +   | +   | +   | reloc   | relocation-mode                      |
| StoneCracker 4.04 Addr                                    | +   | +   | -   | -   | addr    | -                                    |
| StoneCracker 4.04 Data                                    | +   | +   | +   | +   | data    | target-length, user-target           |
| StoneCracker 4.04 Library                                 | +   | +   | +   | +   | reloc   | relocation-mode                      |
| SubPacker 1.0                                             | +   | +   | -   | -   | data    | target-length, user-target           |
| Super Cruncher 2.7                                        | +   | +   | +   | +   | reloc   | relocation-mode                      |
| Switch Cruncher                                           | +   | +   | -   | -   | addr    | external                             |
| Switch Cruncher Alternate                                 | +   | +   | -   | -   | addr    | external                             |
| Syncro Packer 4.6                                         | +   | +   | -   | -   | addr    | -                                    |
| Syncro Packer 4.6 Pro                                     | +   | +   | -   | -   | addr    | -                                    |
| TetraPack 1.02                                            | +   | +   | -   | -   | addr    | -                                    |
| TetraPack 1.1                                             | +   | +   | -   | -   | addr    | -                                    |
| TetraPack 2.1                                             | +   | +   | -   | -   | addr    | -                                    |
| TetraPack 2.1 Pro                                         | +   | +   | -   | -   | addr    | -                                    |
| TetraPack 2.2                                             | +   | +   | -   | -   | addr    | -                                    |
| TetraPack 2.2 Pro                                         | +   | +   | -   | -   | addr    | -                                    |
| TFA Cruncher 1.54                                         | +   | +   | -   | -   | addr    | -                                    |
| The Champ data cruncher                                   | +   | +   | -   | -   | data    | target-length, user-target, external |
| The linear IFF-ILBM modulo cruncher V2.0                  | +   | +   | +   | +   | data    | target-length, user-target, external |
| Time Cruncher 1.7                                         | +   | +   | -   | -   | addr    | -                                    |
| TimeCruncher Data                                         | +   | +   | -   | -   | data    | target-length, user-target, external |
| Titanics Cruncher 1.1                                     | +   | +   | +   | +   | reloc   | relocation-mode                      |
| Titanics Cruncher 1.2                                     | +   | +   | +   | +   | reloc   | relocation-mode                      |
| TNM Cruncher 1.1                                          | +   | +   | +   | +   | reloc   | relocation-mode                      |
| TPWM Cruncher                                             | +   | +   | -   | -   | data    | external                             |
| TrackMaster LhLib Data                                    | +   | +   | +   | +   | data    | target-length, user-target, external |
| TrashEliminator 1.0                                       | +   | +   | -   | -   | addr    | -                                    |
| TRX-Cruncher                                              | +   | +   | -   | -   | data    | target-length, user-target, external |
| TryIt Cruncher 1.01                                       | +   | +   | -   | -   | addr    | -                                    |
| TSK Cruncher                                              | +   | +   | -   | -   | addr    | -                                    |
| TUC 1.16                                                  | +   | +   | -   | -   | reloc   | external                             |
| TUC 1.16 Data                                             | +   | +   | +   | +   | data    | target-length, user-target, external |
| TurboPacker V1.00 by Pierre Adane                         | +   | +   | -   | -   | data    | target-length, user-target, external |
| TurboSqueezer 5.1                                         | +   | +   | +   | +   | reloc   | relocation-mode                      |
| TurboSqueezer 6.1                                         | +   | +   | +   | +   | reloc   | relocation-mode                      |
| TurboSqueezer 8.0                                         | +   | +   | +   | +   | reloc   | relocation-mode                      |
| TurtleSmasher 1.3                                         | +   | +   | -   | -   | addr    | -                                    |
| TurtleSmasher 2.00                                        | +   | +   | -   | -   | addr    | -                                    |
| TurtleSmasher 2.00 Data                                   | +   | +   | +   | +   | data    | -                                    |
| TWPack (LhLib) Data                                       | +   | +   | -   | -   | data    | target-length, user-target, external |
| Ultimate Packer 1.1                                       | +   | +   | +   | +   | reloc   | relocation-mode                      |
| UNIX Compress                                             | +   | +   | -   | -   | data    | external                             |
| Unknown Cruncher 1                                        | +   | +   | -   | -   | addr    | external                             |
| Unknown Cruncher 2                                        | +   | +   | -   | -   | addr    | external                             |
| Virtual Dreams (VDCO) Data Cruncher                       | +   | +   | -   | -   | data    | target-length, user-target, external |
| WBGuruRemover                                             | +   | +   | -   | -   | reloc   | external                             |
| XPAC optimizer                                            | +   | +   | -   | -   | data    | external                             |
| XPK Crypted                                               | +   | +   | +   | +   | data    | password, target-length, user-target |
| XPK Packed                                                | +   | +   | +   | +   | data    | target-length, user-target           |
| ZeroPacker Data                                           | +   | +   | -   | -   | data    | target-length, user-target, external |
```

## XAD

Library: `xadmaster 12.1`. Reported entries: **120**.

Each row is an XAD client. Scope distinguishes internal/external clients; Class distinguishes file archives, disk archives and filesystems. Recog is the recognition probe size in bytes, not a support score.

```text
| Name                               | Scope    | Version  | Class        |  Recog |
|------------------------------------+----------+----------+--------------+--------|
| 7-Zip                              | external | 2.8      | file         |      6 |
| Ace                                | internal | 1.1      | file         |     14 |
| Ace MS-EXE                         | internal | 1.1      | file         |  65536 |
| Amiga Plus Unpack                  | internal | 1.15     | file         |     12 |
| Amiga Standard FS                  | internal | 1.1      | fs           |      0 |
| AmiPack                            | internal | 1.15     | file         |     12 |
| AMOS Banks                         | external | 1.0      | file         |      6 |
| AMOS Icons Bank                    | external | 1.0      | file         |     80 |
| AMOS Pac.Pic Bank                  | external | 1.0      | file         |     80 |
| AMOS Sample Bank                   | external | 1.0      | file         |     30 |
| AMOS Sourcecode                    | external | 1.0      | file         |     26 |
| AMOS Sprites Bank                  | external | 1.0      | file         |     80 |
| Ar                                 | external | 1.1      | file         |      8 |
| Arc                                | internal | 1.15     | file         |     29 |
| Arc CBM                            | internal | 1.15     | file         |     11 |
| Arc CBM SFX                        | internal | 1.15     | file         |   4075 |
| Arj                                | internal | 1.12     | file         |      4 |
| Arj MS-EXE                         | internal | 1.12     | file         |     32 |
| ASCII encoding                     | external | 1.0      | file         |   4096 |
| BZip                               | external | 1.2      | file         |      4 |
| BZip2                              | external | 1.8      | file         |     14 |
| BZip2 SFX                          | external | 1.8      | file         |   5000 |
| C64s TapeImage                     | external | 1.3      | file         |     96 |
| CAB                                | external | 1.5      | file         |     14 |
| CAB MS-EXE                         | external | 1.5      | file         |  65536 |
| CBM-DOS 1541/1571 FS               | external | 1.6      | fs           |      0 |
| CBM-DOS 1581 FS                    | external | 1.6      | fs           |      0 |
| CBM-DOS 2040/3040 FS               | external | 1.6      | fs           |      0 |
| CD Image                           | external | 1.0      | disk         |   4704 |
| CD-i FS                            | external | 1.0      | fs           |      0 |
| CompDisk                           | internal | 1.15     | disk         |     12 |
| Compress                           | internal | 1.15     | file         |      3 |
| COP!                               | external | 1.3      | disk         |     44 |
| Cpio                               | internal | 2.0      | file         |      6 |
| Crunch                             | internal | 1.15     | file         |    256 |
| CrunchDisk                         | internal | 1.0      | disk         |      4 |
| DCS                                | internal | 1.0      | disk         |      8 |
| DImp                               | external | 1.3      | disk         |     10 |
| DImp SFX                           | external | 1.3      | disk         |   6144 |
| DiskPacked ZipCode                 | external | 1.1      | disk         |    264 |
| DMS                                | internal | 1.11     | file,disk    |     56 |
| DMS SFX                            | internal | 1.11     | file,disk    |    100 |
| El Torito bootable CD              | external | 1.1      | disk         |  36864 |
| EPF                                | external | 1.4      | file         |     17 |
| Game/Demo FS                       | external | 1.1      | fs           |      0 |
| GDC                                | internal | 1.5      | disk         |     28 |
| GZip                               | internal | 1.10     | file         |      3 |
| GZip SFX                           | internal | 1.10     | file         |   5000 |
| HA                                 | external | 1.3      | file         |     22 |
| id PAK                             | external | 1.0      | file         |     12 |
| id WAD                             | external | 1.0      | file         |     12 |
| id WAD2                            | external | 1.0      | file         |     12 |
| ISO 9660 CDFS                      | external | 1.10     | fs           |      0 |
| LBR C64                            | external | 1.0      | file         |     11 |
| LhA                                | internal | 1.12     | file         |      4 |
| LhA C64 SFX                        | internal | 1.12     | file         |   3728 |
| LhA MS-EXE                         | internal | 1.12     | file         |     44 |
| LhA SFX                            | internal | 1.12     | file         |     48 |
| LhF                                | internal | 1.0      | file         |      8 |
| LhPak SFX                          | external | 1.10     | file         |    100 |
| LhSFX                              | external | 1.10     | file         |    100 |
| LhWarp                             | internal | 1.15     | disk         |     20 |
| LightFileSystem FS                 | external | 1.5      | fs           |      0 |
| LU                                 | external | 1.5      | file         |    128 |
| LyNX                               | external | 1.2      | file         |    254 |
| LZX                                | external | 1.9      | file         |     10 |
| MacBinary                          | external | 1.11     | file         |    128 |
| MakeSFX 1.0                        | external | 1.1      | file         |     66 |
| MakeSFX 1.2                        | external | 1.1      | file         |    190 |
| Marc's DiskCruncher                | internal | 1.0      | disk         |      4 |
| Master Boot Record                 | external | 1.0      | disk         |   1024 |
| Microsoft FAT FS                   | internal | 1.1      | fs           |      0 |
| MS-TNEF                            | external | 1.2      | file         |     32 |
| MSA                                | external | 1.1      | disk         |     10 |
| MXM-Simple Archive SFX             | internal | 1.4      | file         |    100 |
| NiteTimeGamesDos FS                | external | 1.6      | fs           |      0 |
| OutlookExpress4 Mailbox            | external | 1.1      | file         |      8 |
| PackDev                            | internal | 1.4      | disk         |      4 |
| PackDir                            | external | 1.0      | file         |      9 |
| PackDisk                           | internal | 1.1      | disk         |     10 |
| PackIt                             | external | 1.11     | file         |      4 |
| PAK SFX                            | external | 1.0      | file         |    294 |
| PC64 File                          | external | 1.2      | file         |     26 |
| PCompress PACK                     | external | 1.10     | file         |     50 |
| R.A.W. data                        | external | 1.0      | file         |    480 |
| RigidDiskBlock                     | external | 1.0      | disk         |   8192 |
| RPM                                | external | 1.2      | file         |      4 |
| S-Omni                             | external | 1.10     | file         |    100 |
| S-Pack                             | internal | 1.0      | file         |      6 |
| S-Pack SFX                         | internal | 1.0      | file         |    100 |
| SanityOS FS                        | internal | 1.3      | fs           |      0 |
| Savage Compressor                  | internal | 1.12     | disk         |     31 |
| SDS Software SFX                   | internal | 1.11     | file         |    100 |
| Sensi disk FS                      | external | 1.5      | fs           |      0 |
| SFS3 FS                            | external | 1.3      | fs           |      0 |
| Shrink                             | internal | 1.0      | file         |     24 |
| Sout Data                          | external | 1.0      | file         |   1034 |
| SQ                                 | internal | 1.15     | file         |      6 |
| StuffIt                            | external | 1.11     | file         |     22 |
| StuffIt 5                          | external | 1.11     | file         |    100 |
| StuffIt 5 MS-EXE                   | external | 1.11     | file         |   8192 |
| SuperDuper3                        | internal | 1.3      | disk         |     12 |
| Tar                                | internal | 1.10     | file         |    512 |
| TR-DOS FS                          | external | 1.1      | fs           |      0 |
| Trackmo-DOS FS                     | external | 1.5      | fs           |      0 |
| Unreal package                     | external | 1.0      | file         |      8 |
| Warp                               | internal | 1.15     | disk         |     26 |
| WinZip MS-EXE                      | internal | 1.10     | file         |  20480 |
| Wrapster                           | external | 1.3      | file         |     32 |
| Wrapster 3                         | external | 1.3      | file         |     32 |
| X64 DiskImage                      | external | 1.1      | disk         |    320 |
| xDisk                              | internal | 1.5      | disk         |      4 |
| xMash                              | internal | 1.4      | disk         |      3 |
| XPK Archive                        | internal | 1.0      | file         |     30 |
| ZAP                                | external | 1.2      | disk         |     40 |
| Zip                                | internal | 1.10     | file         |      8 |
| Zip MS-EXE                         | internal | 1.10     | file         |  65536 |
| Zoo                                | internal | 1.12     | file         |     24 |
| Zoom                               | external | 1.10     | disk         |     76 |
| Zoom 5                             | external | 1.10     | disk         |     76 |
```
