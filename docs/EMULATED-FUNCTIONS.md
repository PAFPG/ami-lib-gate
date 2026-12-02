# Emulated LVOs

This inventory is generated from [`resources/LVOs.i`](../resources/LVOs.i). Every registered
library/LVO pair appears exactly once in the detailed sections below.

On native Linux, host-backed DOS file and directory calls use POSIX filesystem
metadata. Wildcard enumeration skips symlinks and special files rather than
following them during recursive traversal. This changes no guest LVO numbers or
emulation status.

Status meanings:

- **Fully emulated**: meaningful behavior is implemented for the emulator model.
- **Partially emulated**: a limited, synthetic, host-backed, or flow-specific behavior is implemented.
- **Stub returning 0**: an active handler intentionally performs no operation and returns `0`.
- **Not implemented**: the LVO is registered in `resources/LVOs.i`, but has no active handler in this project.

The fully emulated classification describes the supported emulator/project model; it does not claim
that every AmigaOS edge case or platform-specific behavior is reproduced.

## Coverage summary

| Library | Registered | Fully | Partial | Stub | Not implemented |
| --- | ---: | ---: | ---: | ---: | ---: |
| `amigaguide.library` | 17 | 0 | 0 | 0 | 17 |
| `asl.library` | 6 | 0 | 0 | 0 | 6 |
| `xpkmaster.library` | 14 | 11 | 0 | 0 | 3 |
| `xfdmaster.library` | 22 | 12 | 0 | 0 | 10 |
| `xadmaster.library` | 25 | 11 | 0 | 0 | 14 |
| `xvs.library` | 14 | 11 | 0 | 0 | 3 |
| `battclock.resource` | 5 | 0 | 0 | 0 | 5 |
| `battmem.resource` | 4 | 0 | 0 | 0 | 4 |
| `bullet.library` | 5 | 0 | 0 | 0 | 5 |
| `card.resource` | 17 | 0 | 0 | 0 | 17 |
| `ciaa.resource` | 4 | 0 | 0 | 0 | 4 |
| `ciab.resource` | 4 | 0 | 0 | 0 | 4 |
| `colorwheel.library` | 2 | 0 | 0 | 0 | 2 |
| `commodities.library` | 30 | 0 | 0 | 0 | 30 |
| `console.device` | 6 | 0 | 0 | 0 | 6 |
| `datatypes.library` | 16 | 0 | 0 | 0 | 16 |
| `disk.resource` | 6 | 0 | 0 | 0 | 6 |
| `diskfont.library` | 5 | 0 | 0 | 0 | 5 |
| `dos.library` | 159 | 0 | 42 | 1 | 116 |
| `dtclass.library (?)` | 1 | 0 | 0 | 0 | 1 |
| `exec.library` | 126 | 13 | 37 | 3 | 73 |
| `expansion.library` | 23 | 0 | 0 | 0 | 23 |
| `gadtools.library` | 25 | 0 | 0 | 0 | 25 |
| `graphics.library` | 170 | 0 | 0 | 1 | 169 |
| `icon.library` | 19 | 0 | 0 | 0 | 19 |
| `iffparse.library` | 40 | 0 | 0 | 0 | 40 |
| `input.device` | 1 | 0 | 0 | 0 | 1 |
| `intuition.library` | 128 | 0 | 2 | 2 | 124 |
| `keymap.library` | 4 | 0 | 0 | 0 | 4 |
| `layers.library` | 32 | 0 | 0 | 0 | 32 |
| `locale.library` | 24 | 13 | 3 | 3 | 5 |
| `mathffp.library` | 12 | 0 | 0 | 0 | 12 |
| `mathieeedoubbas.library` | 12 | 0 | 0 | 0 | 12 |
| `mathieeedoubtrans.library` | 17 | 0 | 0 | 0 | 17 |
| `mathieeesignbas.library` | 12 | 0 | 0 | 0 | 12 |
| `mathieeesigntrans.library` | 17 | 0 | 0 | 0 | 17 |
| `mathtrans.library` | 17 | 0 | 0 | 0 | 17 |
| `misc.resource` | 2 | 0 | 0 | 0 | 2 |
| `potgo.resource` | 3 | 0 | 0 | 0 | 3 |
| `ramdrive.device` | 2 | 0 | 0 | 0 | 2 |
| `rexxsyslib.library` | 10 | 0 | 0 | 0 | 10 |
| `timer.device` | 5 | 0 | 1 | 0 | 4 |
| `translator.library` | 1 | 0 | 0 | 0 | 1 |
| `utility.library` | 38 | 12 | 4 | 0 | 22 |
| `workbench.library` | 10 | 0 | 0 | 0 | 10 |
| `lowlevel.library` | 23 | 0 | 0 | 0 | 23 |
| `nonvolatile.library` | 7 | 0 | 0 | 0 | 7 |

**Total:** 1142 registered LVOs; 83 fully emulated, 88 partially emulated, 9 stubs, and 962 not implemented.

## Active vectors outside resources/LVOs.i

The following active paths are intentionally not counted in the registry coverage above:

- `exec.library`: private vectors `-1` and `-4096`, plus `-810` (`TaggedOpenLibrary`) and `-816`.
- `timer.device`: standard `BeginIO` at `-48`; this offset is named `SubTime` in `resources/LVOs.i`, so the registered `SubTime` entry remains not implemented.
- `xvs.library`: bootstrap `xvsOpen` at `-6`.

## Detailed inventory

## `amigaguide.library`

No active handler source is registered for this library.

Registered: **17**; fully: **0**, partial: **0**, stub: **0**, not implemented: **17**.

### Fully emulated (0)

None.

### Partially emulated (0)

None.

### Stub returning 0 (0)

None.

### Not implemented (17)

| LVO | Function |
| ---: | --- |
| -30 | `AGARexxHost` |
| -36 | `LockAmigaGuideBase` |
| -42 | `UnlockAmigaGuideBase` |
| -54 | `OpenAmigaGuideA` |
| -60 | `OpenAmigaGuideAsyncA` |
| -66 | `CloseAmigaGuide` |
| -72 | `AmigaGuideSignal` |
| -78 | `GetAmigaGuideMsg` |
| -84 | `ReplyAmigaGuideMsg` |
| -90 | `SetAmigaGuideContextA` |
| -96 | `SendAmigaGuideContextA` |
| -102 | `SendAmigaGuideCmdA` |
| -108 | `SetAmigaGuideAttrsA` |
| -114 | `GetAmigaGuideAttr` |
| -138 | `AddAmigaGuideHostA` |
| -144 | `RemoveAmigaGuideHostA` |
| -210 | `GetAmigaGuideString` |

## `asl.library`

No active handler source is registered for this library.

Registered: **6**; fully: **0**, partial: **0**, stub: **0**, not implemented: **6**.

### Fully emulated (0)

None.

### Partially emulated (0)

None.

### Stub returning 0 (0)

None.

### Not implemented (6)

| LVO | Function |
| ---: | --- |
| -30 | `AllocFileRequest` |
| -36 | `FreeFileRequest` |
| -42 | `RequestFile` |
| -48 | `AllocAslRequest` |
| -54 | `FreeAslRequest` |
| -60 | `AslRequest` |

## `xpkmaster.library`

Active handler source: [`xpk_bridge.c`](../src/bridges/xpk_bridge.c).

Registered: **14**; fully: **11**, partial: **0**, stub: **0**, not implemented: **3**.

### Fully emulated (11)

| LVO | Function |
| ---: | --- |
| -36 | `XpkExamine` |
| -42 | `XpkPack` |
| -48 | `XpkUnpack` |
| -54 | `XpkOpen` |
| -60 | `XpkRead` |
| -66 | `XpkWrite` |
| -78 | `XpkClose` |
| -84 | `XpkQuery` |
| -90 | `XpkAllocObject` |
| -96 | `XpkFreeObject` |
| -108 | `XpkFault` |

### Partially emulated (0)

None.

### Stub returning 0 (0)

None.

### Not implemented (3)

| LVO | Function |
| ---: | --- |
| -72 | `XpkSeek` |
| -102 | `XpkPrintFault` |
| -114 | `XpkPassRequest` |

## `xfdmaster.library`

Active handler source: [`xfd_bridge.c`](../src/bridges/xfd_bridge.c).

Registered: **22**; fully: **12**, partial: **0**, stub: **0**, not implemented: **10**.

### Fully emulated (12)

| LVO | Function |
| ---: | --- |
| -54 | `xfdRecogBuffer` |
| -60 | `xfdDecrunchBuffer` |
| -66 | `xfdRecogSegment` |
| -72 | `xfdDecrunchSegment` |
| -90 | `xfdTestHunkStructureNew` |
| -114 | `xfdAllocObject` |
| -120 | `xfdFreeObject` |
| -126 | `xfdRecogLinker` |
| -132 | `xfdUnlink` |
| -138 | `xfdScanData` |
| -144 | `xfdFreeScanList` |
| -156 | `xfdInitScanHook` |

### Partially emulated (0)

None.

### Stub returning 0 (0)

None.

### Not implemented (10)

| LVO | Function |
| ---: | --- |
| -30 | `xfdAllocBufferInfo` |
| -36 | `xfdFreeBufferInfo` |
| -42 | `xfdAllocSegmentInfo` |
| -48 | `xfdFreeSegmentInfo` |
| -78 | `xfdGetErrorText` |
| -84 | `xfdTestHunkStructure` |
| -96 | `xfdRelocate` |
| -102 | `xfdTestHunkStructureFlags` |
| -108 | `xfdStripHunks` |
| -150 | `xfdObjectType` |

## `xadmaster.library`

Active handler source: [`xad_bridge.c`](../src/bridges/xad_bridge.c).

Registered: **25**; fully: **11**, partial: **0**, stub: **0**, not implemented: **14**.

### Fully emulated (11)

| LVO | Function |
| ---: | --- |
| -30 | `xadAllocObjectA` |
| -36 | `xadFreeObjectA` |
| -42 | `xadRecogFileA` |
| -48 | `xadGetInfoA` |
| -54 | `xadFreeInfo` |
| -60 | `xadFileUnArcA` |
| -66 | `xadDiskUnArcA` |
| -72 | `xadGetErrorText` |
| -78 | `xadGetClientInfo` |
| -132 | `xadGetDiskInfoA` |
| -138 | `xadDiskFileUnArcA` |

### Partially emulated (0)

None.

### Stub returning 0 (0)

None.

### Not implemented (14)

| LVO | Function |
| ---: | --- |
| -84 | `xadHookAccess` |
| -90 | `xadConvertDatesA` |
| -96 | `xadCalcCRC16` |
| -102 | `xadCalcCRC32` |
| -108 | `xadAllocVec` |
| -114 | `xadCopyMem` |
| -120 | `xadHookTagAccessA` |
| -126 | `xadConvertProtectionA` |
| -144 | `xadGetHookAccessA` |
| -150 | `xadFreeHookAccessA` |
| -156 | `xadAddFileEntryA` |
| -162 | `xadAddDiskEntryA` |
| -168 | `xadGetFilenameA` |
| -174 | `xadConvertNameA` |

## `xvs.library`

Active handler source: [`xvs_bridge.c`](../src/bridges/xvs_bridge.c).

Registered: **14**; fully: **11**, partial: **0**, stub: **0**, not implemented: **3**.

### Fully emulated (11)

| LVO | Function |
| ---: | --- |
| -30 | `xvsSelfTest` |
| -36 | `xvsCreateVirusList` |
| -42 | `xvsFreeVirusList` |
| -48 | `xvsAllocObject` |
| -54 | `xvsFreeObject` |
| -66 | `xvsCheckBootblock` |
| -72 | `xvsInstallBootblock` |
| -84 | `xvsCheckSector` |
| -90 | `xvsRepairSector` |
| -96 | `xvsCheckFile` |
| -102 | `xvsRepairFile` |

### Partially emulated (0)

None.

### Stub returning 0 (0)

None.

### Not implemented (3)

| LVO | Function |
| ---: | --- |
| -60 | `xvsObjectType` |
| -78 | `xvsSumBootblock` |
| -108 | `xvsSurveyMemory` |

## `battclock.resource`

No active handler source is registered for this library.

Registered: **5**; fully: **0**, partial: **0**, stub: **0**, not implemented: **5**.

### Fully emulated (0)

None.

### Partially emulated (0)

None.

### Stub returning 0 (0)

None.

### Not implemented (5)

| LVO | Function |
| ---: | --- |
| -6 | `ResetBattClock` |
| -12 | `ReadBattClock` |
| -18 | `WriteBattClock` |
| -24 | `ReadBattClockMem` |
| -30 | `WriteBattClockMem` |

## `battmem.resource`

No active handler source is registered for this library.

Registered: **4**; fully: **0**, partial: **0**, stub: **0**, not implemented: **4**.

### Fully emulated (0)

None.

### Partially emulated (0)

None.

### Stub returning 0 (0)

None.

### Not implemented (4)

| LVO | Function |
| ---: | --- |
| -6 | `ObtainBattSemaphore` |
| -12 | `ReleaseBattSemaphore` |
| -18 | `ReadBattMem` |
| -24 | `WriteBattMem` |

## `bullet.library`

No active handler source is registered for this library.

Registered: **5**; fully: **0**, partial: **0**, stub: **0**, not implemented: **5**.

### Fully emulated (0)

None.

### Partially emulated (0)

None.

### Stub returning 0 (0)

None.

### Not implemented (5)

| LVO | Function |
| ---: | --- |
| -30 | `OpenEngine` |
| -36 | `CloseEngine` |
| -42 | `SetInfoA` |
| -48 | `ObtainInfoA` |
| -54 | `ReleaseInfoA` |

## `card.resource`

No active handler source is registered for this library.

Registered: **17**; fully: **0**, partial: **0**, stub: **0**, not implemented: **17**.

### Fully emulated (0)

None.

### Partially emulated (0)

None.

### Stub returning 0 (0)

None.

### Not implemented (17)

| LVO | Function |
| ---: | --- |
| -6 | `OwnCard` |
| -12 | `ReleaseCard` |
| -18 | `GetCardMap` |
| -24 | `BeginCardAccess` |
| -30 | `EndCardAccess` |
| -36 | `ReadCardStatus` |
| -42 | `CardResetRemove` |
| -48 | `CardMiscControl` |
| -54 | `CardAccessSpeed` |
| -60 | `CardProgramVoltage` |
| -66 | `CardResetCard` |
| -72 | `CopyTuple` |
| -78 | `DeviceTuple` |
| -84 | `IfAmigaXIP` |
| -90 | `CardForceChange` |
| -96 | `CardChangeCount` |
| -102 | `CardInterface` |

## `ciaa.resource`

No active handler source is registered for this library.

Registered: **4**; fully: **0**, partial: **0**, stub: **0**, not implemented: **4**.

### Fully emulated (0)

None.

### Partially emulated (0)

None.

### Stub returning 0 (0)

None.

### Not implemented (4)

| LVO | Function |
| ---: | --- |
| -6 | `AddICRVector` |
| -12 | `RemICRVector` |
| -18 | `AbleICR` |
| -24 | `SetICR` |

## `ciab.resource`

No active handler source is registered for this library.

Registered: **4**; fully: **0**, partial: **0**, stub: **0**, not implemented: **4**.

### Fully emulated (0)

None.

### Partially emulated (0)

None.

### Stub returning 0 (0)

None.

### Not implemented (4)

| LVO | Function |
| ---: | --- |
| -6 | `AddICRVector` |
| -12 | `RemICRVector` |
| -18 | `AbleICR` |
| -24 | `SetICR` |

## `colorwheel.library`

No active handler source is registered for this library.

Registered: **2**; fully: **0**, partial: **0**, stub: **0**, not implemented: **2**.

### Fully emulated (0)

None.

### Partially emulated (0)

None.

### Stub returning 0 (0)

None.

### Not implemented (2)

| LVO | Function |
| ---: | --- |
| -30 | `ConvertHSBToRGB` |
| -36 | `ConvertRGBToHSB` |

## `commodities.library`

No active handler source is registered for this library.

Registered: **30**; fully: **0**, partial: **0**, stub: **0**, not implemented: **30**.

### Fully emulated (0)

None.

### Partially emulated (0)

None.

### Stub returning 0 (0)

None.

### Not implemented (30)

| LVO | Function |
| ---: | --- |
| -30 | `CreateCxObj` |
| -36 | `CxBroker` |
| -42 | `ActivateCxObj` |
| -48 | `DeleteCxObj` |
| -54 | `DeleteCxObjAll` |
| -60 | `CxObjType` |
| -66 | `CxObjError` |
| -72 | `ClearCxObjError` |
| -78 | `SetCxObjPri` |
| -84 | `AttachCxObj` |
| -90 | `EnqueueCxObj` |
| -96 | `InsertCxObj` |
| -102 | `RemoveCxObj` |
| -108 | `FindBroker` |
| -114 | `SetTranslate` |
| -120 | `SetFilter` |
| -126 | `SetFilterIX` |
| -132 | `ParseIX` |
| -138 | `CxMsgType` |
| -144 | `CxMsgData` |
| -150 | `CxMsgID` |
| -156 | `DivertCxMsg` |
| -162 | `RouteCxMsg` |
| -168 | `DisposeCxMsg` |
| -174 | `InvertKeyMap` |
| -180 | `AddIEvents` |
| -186 | `CopyBrokerList` |
| -192 | `FreeBrokerList` |
| -198 | `BrokerCommand` |
| -204 | `MatchIX` |

## `console.device`

No active handler source is registered for this library.

Registered: **6**; fully: **0**, partial: **0**, stub: **0**, not implemented: **6**.

### Fully emulated (0)

None.

### Partially emulated (0)

None.

### Stub returning 0 (0)

None.

### Not implemented (6)

| LVO | Function |
| ---: | --- |
| -42 | `CDInputHandler` |
| -48 | `RawKeyConvert` |
| -54 | `GetConSnip` |
| -60 | `SetConSnip` |
| -66 | `AddConSnipHook` |
| -72 | `RemConSnipHook` |

## `datatypes.library`

No active handler source is registered for this library.

Registered: **16**; fully: **0**, partial: **0**, stub: **0**, not implemented: **16**.

### Fully emulated (0)

None.

### Partially emulated (0)

None.

### Stub returning 0 (0)

None.

### Not implemented (16)

| LVO | Function |
| ---: | --- |
| -30 | `RLDispatch` |
| -36 | `ObtainDataTypeA` |
| -42 | `ReleaseDataType` |
| -48 | `NewDTObjectA` |
| -54 | `DisposeDTObject` |
| -60 | `SetDTAttrsA` |
| -66 | `GetDTAttrsA` |
| -72 | `AddDTObject` |
| -78 | `RefreshDTObjectA` |
| -84 | `DoAsyncLayout` |
| -90 | `DoDTMethodA` |
| -96 | `RemoveDTObject` |
| -102 | `GetDTMethods` |
| -108 | `GetDTTriggerMethods` |
| -114 | `PrintDTObjectA` |
| -138 | `GetDTString` |

## `disk.resource`

No active handler source is registered for this library.

Registered: **6**; fully: **0**, partial: **0**, stub: **0**, not implemented: **6**.

### Fully emulated (0)

None.

### Partially emulated (0)

None.

### Stub returning 0 (0)

None.

### Not implemented (6)

| LVO | Function |
| ---: | --- |
| -6 | `AllocUnit` |
| -12 | `FreeUnit` |
| -18 | `GetUnit` |
| -24 | `GiveUnit` |
| -30 | `GetUnitID` |
| -36 | `ReadUnitID` |

## `diskfont.library`

No active handler source is registered for this library.

Registered: **5**; fully: **0**, partial: **0**, stub: **0**, not implemented: **5**.

### Fully emulated (0)

None.

### Partially emulated (0)

None.

### Stub returning 0 (0)

None.

### Not implemented (5)

| LVO | Function |
| ---: | --- |
| -30 | `OpenDiskFont` |
| -36 | `AvailFonts` |
| -42 | `NewFontContents` |
| -48 | `DisposeFontContents` |
| -54 | `NewScaledDiskFont` |

## `dos.library`

Active handler source: [`trap_lib_dos.c`](../src/bridges/trap_lib_dos.c).

Registered: **159**; fully: **0**, partial: **42**, stub: **1**, not implemented: **116**.

`VPrintf`, `PutStr`, and `PrintFault` preserve guest text up to the shared
bridge formatting buffer limit.

### Fully emulated (0)

None.

### Partially emulated (42)

| LVO | Function |
| ---: | --- |
| -30 | `Open` |
| -36 | `Close` |
| -42 | `Read` |
| -48 | `Write` |
| -54 | `Input` |
| -60 | `Output` |
| -66 | `Seek` |
| -72 | `DeleteFile` |
| -84 | `Lock` |
| -90 | `UnLock` |
| -102 | `Examine` |
| -108 | `ExNext` |
| -126 | `CurrentDir` |
| -132 | `IoErr` |
| -150 | `LoadSeg` |
| -156 | `UnLoadSeg` |
| -192 | `DateStamp` |
| -216 | `IsInteractive` |
| -228 | `AllocDosObject` |
| -234 | `FreeDosObject` |
| -336 | `FGets` |
| -378 | `OpenFromLock` |
| -462 | `SetIoErr` |
| -474 | `PrintFault` |
| -534 | `GetArgStr` |
| -744 | `DateToStr` |
| -792 | `CheckSignal` |
| -798 | `ReadArgs` |
| -810 | `ReadItem` |
| -822 | `MatchFirst` |
| -828 | `MatchNext` |
| -834 | `MatchEnd` |
| -840 | `ParsePattern` |
| -846 | `MatchPattern` |
| -870 | `FilePart` |
| -876 | `PathPart` |
| -882 | `AddPart` |
| -906 | `GetVar` |
| -948 | `PutStr` |
| -954 | `VPrintf` |
| -966 | `ParsePatternNoCase` |
| -972 | `MatchPatternNoCase` |

`ReadArgs` supports positional and keyword fields, aliases, `/A`, `/K`, `/S`,
`/N`, and `/M` modifiers. A leading `?` prints the template to stdout and
returns failure, while missing `/A` arguments set `IoErr()` and return `NULL`.

### Stub returning 0 (1)

| LVO | Function |
| ---: | --- |
| -426 | `SetMode` |

### Not implemented (116)

| LVO | Function |
| ---: | --- |
| -78 | `Rename` |
| -96 | `DupLock` |
| -114 | `Info` |
| -120 | `CreateDir` |
| -138 | `CreateProc` |
| -144 | `Exit` |
| -162 | `GetPacket` |
| -168 | `QueuePacket` |
| -174 | `DeviceProc` |
| -180 | `SetComment` |
| -186 | `SetProtection` |
| -198 | `Delay` |
| -204 | `WaitForChar` |
| -210 | `ParentDir` |
| -222 | `Execute` |
| -240 | `DoPkt` |
| -246 | `SendPkt` |
| -252 | `WaitPkt` |
| -258 | `ReplyPkt` |
| -264 | `AbortPkt` |
| -270 | `LockRecord` |
| -276 | `LockRecords` |
| -282 | `UnLockRecord` |
| -288 | `UnLockRecords` |
| -294 | `SelectInput` |
| -300 | `SelectOutput` |
| -306 | `FGetC` |
| -312 | `FPutC` |
| -318 | `UnGetC` |
| -324 | `FRead` |
| -330 | `FWrite` |
| -342 | `FPuts` |
| -348 | `VFWritef` |
| -354 | `VFPrintf` |
| -360 | `Flush` |
| -366 | `SetVBuf` |
| -372 | `DupLockFromFH` |
| -384 | `ParentOffH` |
| -390 | `ExamineFH` |
| -396 | `SetFileDate` |
| -402 | `NameFromLock` |
| -408 | `NameFromFH` |
| -414 | `SplitName` |
| -420 | `SameLock` |
| -432 | `ExAll` |
| -438 | `ReadLink` |
| -444 | `MakeLink` |
| -450 | `ChangeMode` |
| -456 | `SetFileSize` |
| -468 | `Fault` |
| -480 | `ErrorReport` |
| -492 | `Cli` |
| -498 | `CreateNewProc` |
| -504 | `RunCommand` |
| -510 | `GetConsoleTask` |
| -516 | `SetConsoleTask` |
| -522 | `GetFileSysTask` |
| -528 | `SetFileSysTask` |
| -540 | `SetArgStr` |
| -546 | `FindCliProc` |
| -552 | `MaxCli` |
| -558 | `SetCurrentDirName` |
| -564 | `GetCurrentDirName` |
| -570 | `SetProgramName` |
| -576 | `GetProgramName` |
| -582 | `SetPrompt` |
| -588 | `GetPrompt` |
| -594 | `SetProgramDir` |
| -600 | `GetProgramDir` |
| -606 | `SystemTagList` |
| -612 | `AssignLock` |
| -618 | `AssignLate` |
| -624 | `AssignPath` |
| -630 | `AssignAdd` |
| -636 | `RemAssignList` |
| -642 | `GetDeviceProc` |
| -648 | `FreeDeviceProc` |
| -654 | `LockDosList` |
| -660 | `UnLockDosList` |
| -666 | `AttemptLockDosList` |
| -672 | `RemDosEntry` |
| -678 | `AddDosEntry` |
| -684 | `FindDosEntry` |
| -690 | `NextDosEntry` |
| -696 | `MakeDosEntry` |
| -702 | `FreeDosEntry` |
| -708 | `IsFileSystem` |
| -714 | `Format` |
| -720 | `Relabel` |
| -726 | `Inhibit` |
| -732 | `AddBuffers` |
| -738 | `CompareDates` |
| -750 | `StrToDate` |
| -756 | `InternalLoadSeg` |
| -762 | `InternalUnLoadSeg` |
| -768 | `NewLoadSeg` |
| -774 | `AddSegment` |
| -780 | `FindSegment` |
| -786 | `RemSegment` |
| -804 | `FindArg` |
| -816 | `StrToLong` |
| -852 | `DosNameFromAnchor` |
| -858 | `FreeArgs` |
| -888 | `StartNotify` |
| -894 | `EndNotify` |
| -900 | `SetVar` |
| -912 | `DeleteVar` |
| -918 | `FindVar` |
| -924 | `CliInit` |
| -930 | `CliInitNewCli` |
| -936 | `CliInitRun` |
| -942 | `WriteChars` |
| -978 | `DosGetString` |
| -984 | `SameDevice` |
| -990 | `ExAllEnd` |
| -996 | `SetOwner` |

## `dtclass.library (?)`

No active handler source is registered for this library.

Registered: **1**; fully: **0**, partial: **0**, stub: **0**, not implemented: **1**.

### Fully emulated (0)

None.

### Partially emulated (0)

None.

### Stub returning 0 (0)

None.

### Not implemented (1)

| LVO | Function |
| ---: | --- |
| -30 | `ObtainEngine` |

## `exec.library`

Active handler source: [`trap_lib_exec.c`](../src/bridges/trap_lib_exec.c).

Registered: **126**; fully: **13**, partial: **37**, stub: **3**, not implemented: **73**.

`RawDoFmt` supports guest `%s`, integer, character, and literal format output;
guest strings are read up to the emulated memory safety limit used by the
handler.
`AvailMem` reports the configured emulated RAM for `MEMF_TOTAL` and derives
free and largest-block values from the active Exec heap and its free blocks.

### Fully emulated (13)

| LVO | Function |
| ---: | --- |
| -198 | `AllocMem` |
| -210 | `FreeMem` |
| -240 | `AddHead` |
| -246 | `AddTail` |
| -252 | `Remove` |
| -300 | `SetTaskPri` |
| -306 | `SetSignal` |
| -330 | `AllocSignal` |
| -336 | `FreeSignal` |
| -624 | `CopyMem` |
| -630 | `CopyMemQuick` |
| -684 | `AllocVec` |
| -690 | `FreeVec` |

### Partially emulated (37)

| LVO | Function |
| ---: | --- |
| -78 | `InitStruct` |
| -84 | `MakeLibrary` |
| -96 | `FindResident` |
| -102 | `InitResident` |
| -132 | `Forbid` |
| -138 | `Permit` |
| -216 | `AvailMem` |
| -276 | `FindName` |
| -294 | `FindTask` |
| -372 | `GetMsg` |
| -378 | `ReplyMsg` |
| -384 | `WaitPort` |
| -396 | `AddLibrary` |
| -408 | `OldOpenLibrary` |
| -414 | `CloseLibrary` |
| -420 | `SetFunction` |
| -444 | `OpenDevice` |
| -462 | `SendIO` |
| -522 | `RawDoFmt` |
| -552 | `OpenLibrary` |
| -558 | `InitSemaphore` |
| -564 | `ObtainSemaphore` |
| -570 | `ReleaseSemaphore` |
| -576 | `AttemptSemaphore` |
| -582 | `ObtainSemaphoreList` |
| -588 | `ReleaseSemaphoreList` |
| -594 | `FindSemaphore` |
| -600 | `AddSemaphore` |
| -606 | `RemSemaphore` |
| -636 | `CacheClearU` |
| -642 | `CacheClearE` |
| -678 | `ObtainSemaphoreShared` |
| -696 | `CreatePrivatePool` |
| -702 | `DeletePrivatePool` |
| -708 | `AllocPooled` |
| -714 | `FreePooled` |
| -732 | `StackSwap` |

### Stub returning 0 (3)

| LVO | Function |
| ---: | --- |
| -450 | `CloseDevice` |
| -498 | `OpenResource` |
| -618 | `AddMemList` |

### Not implemented (73)

| LVO | Function |
| ---: | --- |
| -30 | `Supervisor` |
| -36 | `ExitIntr` |
| -42 | `Schedule` |
| -48 | `Reschedule` |
| -54 | `Switch` |
| -60 | `Dispatch` |
| -66 | `Exception` |
| -72 | `InitCode` |
| -90 | `MakeFunctions` |
| -108 | `Alert` |
| -114 | `Debug` |
| -120 | `Disable` |
| -126 | `Enable` |
| -144 | `SetSR` |
| -150 | `SuperState` |
| -156 | `UserState` |
| -162 | `SetIntVector` |
| -168 | `AddIntServer` |
| -174 | `RemIntServer` |
| -180 | `Cause` |
| -186 | `Allocate` |
| -192 | `Deallocate` |
| -204 | `AllocAbs` |
| -222 | `AllocEntry` |
| -228 | `FreeEntry` |
| -234 | `Insert` |
| -258 | `RemHead` |
| -264 | `RemTail` |
| -270 | `Enqueue` |
| -282 | `AddTask` |
| -288 | `RemTask` |
| -312 | `SetExcept` |
| -318 | `Wait` |
| -324 | `Signal` |
| -342 | `AllocTrap` |
| -348 | `FreeTrap` |
| -354 | `AddPort` |
| -360 | `RemPort` |
| -366 | `PutMsg` |
| -390 | `FindPort` |
| -402 | `RemLibrary` |
| -426 | `SumLibrary` |
| -432 | `AddDevice` |
| -438 | `RemDevice` |
| -456 | `DoIO` |
| -468 | `CheckIO` |
| -474 | `WaitIO` |
| -480 | `AbortIO` |
| -486 | `AddResource` |
| -492 | `RemResource` |
| -504 | `RawIOInit` |
| -510 | `RawMayGetChar` |
| -516 | `RawPutChar` |
| -528 | `GetCC` |
| -534 | `TypeOfMem` |
| -540 | `Procure` |
| -546 | `Vacate` |
| -612 | `SumKickData` |
| -648 | `CacheControl` |
| -654 | `CreateIORequest` |
| -660 | `DeleteIORequest` |
| -666 | `CreateMsgPort` |
| -672 | `DeleteMsgPort` |
| -720 | `AttemptSemaphoreShared` |
| -726 | `ColdReboot` |
| -738 | `ChildFree` |
| -744 | `ChildOrphan` |
| -750 | `ChildStatus` |
| -756 | `ChildWait` |
| -762 | `CachePreDMA` |
| -768 | `CachePostDMA` |
| -774 | `AddMemHandler` |
| -780 | `RemMemHandler` |

## `expansion.library`

No active handler source is registered for this library.

Registered: **23**; fully: **0**, partial: **0**, stub: **0**, not implemented: **23**.

### Fully emulated (0)

None.

### Partially emulated (0)

None.

### Stub returning 0 (0)

None.

### Not implemented (23)

| LVO | Function |
| ---: | --- |
| -30 | `AddConfigDev` |
| -36 | `AddBootNode` |
| -42 | `AllocBoardMem` |
| -48 | `AllocConfigDev` |
| -54 | `AllocExpansionMem` |
| -60 | `ConfigBoard` |
| -66 | `ConfigChain` |
| -72 | `FindConfigDev` |
| -78 | `FreeBoardMem` |
| -84 | `FreeConfigDev` |
| -90 | `FreeExpansionMem` |
| -96 | `ReadExpansionByte` |
| -102 | `ReadExpansionRom` |
| -108 | `RemConfigDev` |
| -114 | `WriteExpansionByte` |
| -120 | `ObtainConfigBinding` |
| -126 | `ReleaseConfigBinding` |
| -132 | `SetCurrentBinding` |
| -138 | `GetCurrentBinding` |
| -144 | `MakeDosNode` |
| -150 | `AddDosNode` |
| -156 | `ExpansionReserved26` |
| -162 | `WriteExpansionWord` |

## `gadtools.library`

No active handler source is registered for this library.

Registered: **25**; fully: **0**, partial: **0**, stub: **0**, not implemented: **25**.

### Fully emulated (0)

None.

### Partially emulated (0)

None.

### Stub returning 0 (0)

None.

### Not implemented (25)

| LVO | Function |
| ---: | --- |
| -30 | `CreateGadgetA` |
| -36 | `FreeGadgets` |
| -42 | `GT_SetGadgetAttrsA` |
| -48 | `CreateMenusA` |
| -54 | `FreeMenus` |
| -60 | `LayoutMenuItemsA` |
| -66 | `LayoutMenusA` |
| -72 | `GT_GetIMsg` |
| -78 | `GT_ReplyIMsg` |
| -84 | `GT_RefreshWindow` |
| -90 | `GT_BeginRefresh` |
| -96 | `GT_EndRefresh` |
| -102 | `GT_FilterIMsg` |
| -108 | `GT_PostFilterIMsg` |
| -114 | `CreateContext` |
| -120 | `DrawBevelBoxA` |
| -126 | `GetVisualInfoA` |
| -132 | `FreeVisualInfoA` |
| -138 | `GTReserved0` |
| -144 | `GTReserved1` |
| -150 | `GTReserved2` |
| -156 | `GTReserved3` |
| -162 | `GTReserved4` |
| -168 | `GTReserved5` |
| -174 | `GT_GetGadgetAttrsA` |

## `graphics.library`

Active handler source: [`trap_lib_graphics.c`](../src/bridges/trap_lib_graphics.c).

Registered: **170**; fully: **0**, partial: **0**, stub: **1**, not implemented: **169**.

### Fully emulated (0)

None.

### Partially emulated (0)

None.

### Stub returning 0 (1)

| LVO | Function |
| ---: | --- |
| -300 | `BltClear` |

### Not implemented (169)

| LVO | Function |
| ---: | --- |
| -30 | `BltBitMap` |
| -36 | `BltTemplate` |
| -42 | `ClearEOL` |
| -48 | `ClearScreen` |
| -54 | `TextLength` |
| -60 | `Text` |
| -66 | `SetFont` |
| -72 | `OpenFont` |
| -78 | `CloseFont` |
| -84 | `AskSoftStyle` |
| -90 | `SetSoftStyle` |
| -96 | `AddBob` |
| -102 | `AddVSprite` |
| -108 | `DoCollision` |
| -114 | `DrawGList` |
| -120 | `InitGels` |
| -126 | `InitMasks` |
| -132 | `RemIBob` |
| -138 | `RemVSprite` |
| -144 | `SetCollision` |
| -150 | `SortGList` |
| -156 | `AddAnimOb` |
| -162 | `Animate` |
| -168 | `GetGBuffers` |
| -174 | `InitGMasks` |
| -180 | `DrawEllipse` |
| -186 | `AreaEllipse` |
| -192 | `LoadRGB4` |
| -198 | `InitRastPort` |
| -204 | `InitVPort` |
| -210 | `MrgCop` |
| -216 | `MakeVPort` |
| -222 | `LoadView` |
| -228 | `WaitBlit` |
| -234 | `SetRast` |
| -240 | `Move` |
| -246 | `Draw` |
| -252 | `AreaMove` |
| -258 | `AreaDraw` |
| -264 | `AreaEnd` |
| -270 | `WaitTOF` |
| -276 | `QBlit` |
| -282 | `InitArea` |
| -288 | `SetRGB4` |
| -294 | `QBSBlit` |
| -306 | `RectFill` |
| -312 | `BltPattern` |
| -318 | `ReadPixel` |
| -324 | `WritePixel` |
| -330 | `Flood` |
| -336 | `PolyDraw` |
| -342 | `SetAPen` |
| -348 | `SetBPen` |
| -354 | `SetDrMd` |
| -360 | `InitView` |
| -366 | `CBump` |
| -372 | `CMove` |
| -378 | `CWait` |
| -384 | `VBeamPos` |
| -390 | `InitBitMap` |
| -396 | `ScrollRaster` |
| -402 | `WaitBOVP` |
| -408 | `GetSprite` |
| -414 | `FreeSprite` |
| -420 | `ChangeSprite` |
| -426 | `MoveSprite` |
| -432 | `LockLayerRom` |
| -438 | `UnlockLayerRom` |
| -444 | `SyncSBitMap` |
| -450 | `CopySBitMap` |
| -456 | `OwnBlitter` |
| -462 | `DisownBlitter` |
| -468 | `InitTmpRas` |
| -474 | `AskFont` |
| -480 | `AddFont` |
| -486 | `RemFont` |
| -492 | `AllocRaster` |
| -498 | `FreeRaster` |
| -504 | `AndRectRegion` |
| -510 | `OrRectRegion` |
| -516 | `NewRegion` |
| -522 | `ClearRectRegion` |
| -528 | `ClearRegion` |
| -534 | `DisposeRegion` |
| -540 | `FreeVPortCopLists` |
| -546 | `FreeCopList` |
| -552 | `ClipBlit` |
| -558 | `XorRectRegion` |
| -564 | `FreeCprList` |
| -570 | `GetColorMap` |
| -576 | `FreeColorMap` |
| -582 | `GetRGB4` |
| -588 | `ScrollVPort` |
| -594 | `UCopperListInit` |
| -600 | `FreeGBuffers` |
| -606 | `BltBitMapRastPort` |
| -612 | `OrRegionRegion` |
| -618 | `XorRegionRegion` |
| -624 | `AndRegionRegion` |
| -630 | `SetRGB4CM` |
| -636 | `BltMaskBitMapRastPort` |
| -642 | `GraphicsReserved1` |
| -648 | `GraphicsReserved2` |
| -654 | `AttemptLockLayerRom` |
| -660 | `GfxNew` |
| -666 | `GfxFree` |
| -672 | `GfxAssociate` |
| -678 | `BitMapScale` |
| -684 | `ScaleDiv` |
| -690 | `TextExtent` |
| -696 | `TextFit` |
| -702 | `GfxLookUp` |
| -708 | `VideoControl` |
| -714 | `OpenMonitor` |
| -720 | `CloseMonitor` |
| -726 | `FindDisplayInfo` |
| -732 | `NextDisplayInfo` |
| -738 | `AddDisplayInfo` |
| -744 | `AddDisplayInfoData` |
| -750 | `SetDisplayInfoData` |
| -756 | `GetDisplayInfoData` |
| -762 | `FontExtent` |
| -768 | `ReadPixelLine8` |
| -774 | `WritePixelLine8` |
| -780 | `ReadPixelArray8` |
| -786 | `WritePixelArray8` |
| -792 | `GetVPModeID` |
| -798 | `ModeNotAvailable` |
| -804 | `WeighTAMatch` |
| -810 | `EraseRect` |
| -816 | `ExtendFont` |
| -822 | `StripFont` |
| -828 | `CalcIVG` |
| -834 | `AttachPalExtra` |
| -840 | `ObtainBestPenA` |
| -846 | `GfxInternal3` |
| -852 | `SetRGB32` |
| -858 | `GetAPen` |
| -864 | `GetBPen` |
| -870 | `GetDrMd` |
| -876 | `GetOutlinePen` |
| -882 | `LoadRGB32` |
| -888 | `SetChipRev` |
| -894 | `SetABPenDrMd` |
| -900 | `GetRGB32` |
| -906 | `GfxSpare1` |
| -918 | `AllocBitMap` |
| -924 | `FreeBitMap` |
| -930 | `GetExtSpriteA` |
| -936 | `CoerceMode` |
| -942 | `ChangeVPBitMap` |
| -948 | `ReleasePen` |
| -954 | `ObtainPen` |
| -960 | `GetBitMapAttr` |
| -966 | `AllocDBufInfo` |
| -972 | `FreeDBufInfo` |
| -978 | `SetOutlinePen` |
| -984 | `SetWriteMask` |
| -990 | `SetMaxPen` |
| -996 | `SetRGB32CM` |
| -1002 | `ScrollRasterBF` |
| -1008 | `FindColor` |
| -1014 | `GfxSpare2` |
| -1020 | `AllocSpriteDataA` |
| -1026 | `ChangeExtSpriteA` |
| -1032 | `FreeSpriteData` |
| -1038 | `SetRPAttrsA` |
| -1044 | `GetRPAttrsA` |
| -1050 | `BestModeIDA` |

## `icon.library`

No active handler source is registered for this library.

Registered: **19**; fully: **0**, partial: **0**, stub: **0**, not implemented: **19**.

### Fully emulated (0)

None.

### Partially emulated (0)

None.

### Stub returning 0 (0)

None.

### Not implemented (19)

| LVO | Function |
| ---: | --- |
| -30 | `OBSOLETEGetWBObject` |
| -36 | `OBSOLETEPutWBObject` |
| -42 | `GetIcon` |
| -48 | `PutIcon` |
| -54 | `FreeFreeList` |
| -60 | `OBSOLETEFreeWBObject` |
| -66 | `OBSOLETEAllocWBObject` |
| -72 | `AddFreeList` |
| -78 | `GetDiskObject` |
| -84 | `PutDiskObject` |
| -90 | `FreeDiskObject` |
| -96 | `FindToolType` |
| -102 | `MatchToolValue` |
| -108 | `BumpRevision` |
| -114 | `FreeAlloc` |
| -120 | `GetDefDiskObject` |
| -126 | `PutDefDiskObject` |
| -132 | `GetDiskObjectNew` |
| -138 | `DeleteDiskObject` |

## `iffparse.library`

No active handler source is registered for this library.

Registered: **40**; fully: **0**, partial: **0**, stub: **0**, not implemented: **40**.

### Fully emulated (0)

None.

### Partially emulated (0)

None.

### Stub returning 0 (0)

None.

### Not implemented (40)

| LVO | Function |
| ---: | --- |
| -30 | `AllocIFF` |
| -36 | `OpenIFF` |
| -42 | `ParseIFF` |
| -48 | `CloseIFF` |
| -54 | `FreeIFF` |
| -60 | `ReadChunkBytes` |
| -66 | `WriteChunkBytes` |
| -72 | `ReadChunkRecords` |
| -78 | `WriteChunkRecords` |
| -84 | `PushChunk` |
| -90 | `PopChunk` |
| -102 | `EntryHandler` |
| -108 | `ExitHandler` |
| -114 | `PropChunk` |
| -120 | `PropChunks` |
| -126 | `StopChunk` |
| -132 | `StopChunks` |
| -138 | `CollectionChunk` |
| -144 | `CollectionChunks` |
| -150 | `StopOnExit` |
| -156 | `FindProp` |
| -162 | `FindCollection` |
| -168 | `FindPropContext` |
| -174 | `CurrentChunk` |
| -180 | `ParentChunk` |
| -186 | `AllocLocalItem` |
| -192 | `LocalItemData` |
| -198 | `SetLocalItemPurge` |
| -204 | `FreeLocalItem` |
| -210 | `FindLocalItem` |
| -216 | `StoreLocalItem` |
| -222 | `StoreItemInContext` |
| -228 | `InitIFF` |
| -234 | `InitIFFasDOS` |
| -240 | `InitIFFasClip` |
| -246 | `OpenClipboard` |
| -252 | `CloseClipboard` |
| -258 | `GoodID` |
| -264 | `GoodType` |
| -270 | `IDtoStr` |

## `input.device`

No active handler source is registered for this library.

Registered: **1**; fully: **0**, partial: **0**, stub: **0**, not implemented: **1**.

### Fully emulated (0)

None.

### Partially emulated (0)

None.

### Stub returning 0 (0)

None.

### Not implemented (1)

| LVO | Function |
| ---: | --- |
| -42 | `PeekQualifier` |

## `intuition.library`

Active handler source: [`trap_lib_intuition.c`](../src/bridges/trap_lib_intuition.c).

Registered: **128**; fully: **0**, partial: **2**, stub: **2**, not implemented: **124**.

### Fully emulated (0)

None.

### Partially emulated (2)

| LVO | Function |
| ---: | --- |
| -84 | `CurrentTime` |
| -90 | `DisplayAlert` |

### Stub returning 0 (2)

| LVO | Function |
| ---: | --- |
| -510 | `LockPubScreen` |
| -516 | `UnlockPubScreen` |

### Not implemented (124)

| LVO | Function |
| ---: | --- |
| -30 | `OpenIntuition` |
| -36 | `Intuition` |
| -42 | `AddGadget` |
| -48 | `ClearDMRequest` |
| -54 | `ClearMenuStrip` |
| -60 | `ClearPointer` |
| -66 | `CloseScreen` |
| -72 | `CloseWindow` |
| -78 | `CloseWorkBench` |
| -96 | `DisplayBeep` |
| -102 | `DoubleClick` |
| -108 | `DrawBorder` |
| -114 | `DrawImage` |
| -120 | `EndRequest` |
| -126 | `GetDefPrefs` |
| -132 | `GetPrefs` |
| -138 | `InitRequester` |
| -144 | `ItemAddress` |
| -150 | `ModifyIDCMP` |
| -156 | `ModifyProp` |
| -162 | `MoveScreen` |
| -168 | `MoveWindow` |
| -174 | `OffGadget` |
| -180 | `OffMenu` |
| -186 | `OnGadget` |
| -192 | `OnMenu` |
| -198 | `OpenScreen` |
| -204 | `OpenWindow` |
| -210 | `OpenWorkBench` |
| -216 | `PrintIText` |
| -222 | `RefreshGadgets` |
| -228 | `RemoveGadget` |
| -234 | `ReportMouse` |
| -240 | `Request` |
| -246 | `ScreenToBack` |
| -252 | `ScreenToFront` |
| -258 | `SetDMRequest` |
| -264 | `SetMenuStrip` |
| -270 | `SetPointer` |
| -276 | `SetWindowTitles` |
| -282 | `ShowTitle` |
| -288 | `SizeWindow` |
| -294 | `ViewAddress` |
| -300 | `ViewPortAddress` |
| -306 | `WindowToBack` |
| -312 | `WindowToFront` |
| -318 | `WindowLimits` |
| -324 | `SetPrefs` |
| -330 | `IntuiTextLength` |
| -336 | `WBenchToBack` |
| -342 | `WBenchToFront` |
| -348 | `AutoRequest` |
| -354 | `BeginRefresh` |
| -360 | `BuildSysRequest` |
| -366 | `EndRefresh` |
| -372 | `FreeSysRequest` |
| -378 | `MakeScreen` |
| -384 | `RemakeDisplay` |
| -390 | `RethinkDisplay` |
| -396 | `AllocRemember` |
| -402 | `AlohaWorkbench` |
| -408 | `FreeRemember` |
| -414 | `LockIBase` |
| -420 | `UnlockIBase` |
| -426 | `GetScreenData` |
| -432 | `RefreshGList` |
| -438 | `AddGList` |
| -444 | `RemoveGList` |
| -450 | `ActivateWindow` |
| -456 | `RefreshWindowFrame` |
| -462 | `ActivateGadget` |
| -468 | `NewModifyProp` |
| -474 | `QueryOverscan` |
| -480 | `MoveWindowInFrontOf` |
| -486 | `ChangeWindowBox` |
| -492 | `SetEditHook` |
| -498 | `SetMouseQueue` |
| -504 | `ZipWindow` |
| -522 | `LockPubScreenList` |
| -528 | `UnlockPubScreenList` |
| -534 | `NextPubScreen` |
| -540 | `SetDefaultPubScreen` |
| -546 | `SetPubScreenModes` |
| -552 | `PubScreenStatus` |
| -558 | `ObtainGIRPort` |
| -564 | `ReleaseGIRPort` |
| -570 | `GadgetMouse` |
| -576 | `SetIPrefs` |
| -582 | `GetDefaultPubScreen` |
| -588 | `EasyRequestArgs` |
| -594 | `BuildEasyRequestArgs` |
| -600 | `SysReqHandler` |
| -606 | `OpenWindowTagList` |
| -612 | `OpenScreenTagList` |
| -618 | `DrawImageState` |
| -624 | `PointInImage` |
| -630 | `EraseImage` |
| -636 | `NewObjectA` |
| -642 | `DisposeObject` |
| -648 | `SetAttrsA` |
| -654 | `GetAttr` |
| -660 | `SetGadgetAttrsA` |
| -666 | `NextObject` |
| -672 | `FindClass` |
| -678 | `MakeClass` |
| -684 | `AddClass` |
| -690 | `GetScreenDrawInfo` |
| -696 | `FreeScreenDrawInfo` |
| -702 | `ResetMenuStrip` |
| -708 | `RemoveClass` |
| -714 | `FreeClass` |
| -720 | `lockPubClass` |
| -726 | `unlockPubClass` |
| -768 | `AllocScreenBuffer` |
| -774 | `FreeScreenBuffer` |
| -780 | `ChangeScreenBuffer` |
| -786 | `ScreenDepth` |
| -792 | `ScreenPosition` |
| -798 | `ScrollWindowRaster` |
| -804 | `LendMenus` |
| -810 | `DoGadgetMethodA` |
| -816 | `SetWindowPointerA` |
| -822 | `TimedDisplayAlert` |
| -828 | `HelpControl` |

## `keymap.library`

No active handler source is registered for this library.

Registered: **4**; fully: **0**, partial: **0**, stub: **0**, not implemented: **4**.

### Fully emulated (0)

None.

### Partially emulated (0)

None.

### Stub returning 0 (0)

None.

### Not implemented (4)

| LVO | Function |
| ---: | --- |
| -30 | `SetKeyMapDefault` |
| -36 | `AskKeyMapDefault` |
| -42 | `MapRawKey` |
| -48 | `MapANSI` |

## `layers.library`

No active handler source is registered for this library.

Registered: **32**; fully: **0**, partial: **0**, stub: **0**, not implemented: **32**.

### Fully emulated (0)

None.

### Partially emulated (0)

None.

### Stub returning 0 (0)

None.

### Not implemented (32)

| LVO | Function |
| ---: | --- |
| -30 | `InitLayers` |
| -36 | `CreateUpfrontLayer` |
| -42 | `CreateBehindLayer` |
| -48 | `UpfrontLayer` |
| -54 | `BehindLayer` |
| -60 | `MoveLayer` |
| -66 | `SizeLayer` |
| -72 | `ScrollLayer` |
| -78 | `BeginUpdate` |
| -84 | `EndUpdate` |
| -90 | `DeleteLayer` |
| -96 | `LockLayer` |
| -102 | `UnlockLayer` |
| -108 | `LockLayers` |
| -114 | `UnlockLayers` |
| -120 | `LockLayerInfo` |
| -126 | `SwapBitsRastPortClipRect` |
| -132 | `WhichLayer` |
| -138 | `UnlockLayerInfo` |
| -144 | `NewLayerInfo` |
| -150 | `DisposeLayerInfo` |
| -156 | `FattenLayerInfo` |
| -162 | `ThinLayerInfo` |
| -168 | `MoveLayerInFrontOf` |
| -174 | `InstallClipRegion` |
| -180 | `MoveSizeLayer` |
| -186 | `CreateUpfrontHookLayer` |
| -192 | `CreateBehindHookLayer` |
| -198 | `InstallLayerHook` |
| -204 | `InstallLayerInfoHook` |
| -210 | `SortLayerCR` |
| -216 | `DoHookClipRects` |

## `locale.library`

Active handler source: [`trap_lib_locale.c`](../src/bridges/trap_lib_locale.c).

Registered: **24**; fully: **13**, partial: **3**, stub: **3**, not implemented: **5**.

### Fully emulated (13)

| LVO | Function |
| ---: | --- |
| -48 | `ConvToLower` |
| -54 | `ConvToUpper` |
| -84 | `IsAlNum` |
| -90 | `IsAlpha` |
| -96 | `IsCntrl` |
| -102 | `IsDigit` |
| -108 | `IsGraph` |
| -114 | `IsLower` |
| -120 | `IsPrint` |
| -126 | `IsPunct` |
| -132 | `IsSpace` |
| -138 | `IsUpper` |
| -144 | `IsXDigit` |

### Partially emulated (3)

| LVO | Function |
| ---: | --- |
| -72 | `GetCatalogStr` |
| -150 | `OpenCatalogA` |
| -156 | `OpenLocale` |

### Stub returning 0 (3)

| LVO | Function |
| ---: | --- |
| -36 | `CloseCatalog` |
| -42 | `CloseLocale` |
| -78 | `GetLocaleStr` |

### Not implemented (5)

| LVO | Function |
| ---: | --- |
| -60 | `FormatDate` |
| -66 | `FormatString` |
| -162 | `ParseDate` |
| -174 | `StrConvert` |
| -180 | `StrnCmp` |

## `mathffp.library`

No active handler source is registered for this library.

Registered: **12**; fully: **0**, partial: **0**, stub: **0**, not implemented: **12**.

### Fully emulated (0)

None.

### Partially emulated (0)

None.

### Stub returning 0 (0)

None.

### Not implemented (12)

| LVO | Function |
| ---: | --- |
| -30 | `SPFix` |
| -36 | `SPFlt` |
| -42 | `SPCmp` |
| -48 | `SPTst` |
| -54 | `SPAbs` |
| -60 | `SPNeg` |
| -66 | `SPAdd` |
| -72 | `SPSub` |
| -78 | `SPMul` |
| -84 | `SPDiv` |
| -90 | `SPFloor` |
| -96 | `SPCeil` |

## `mathieeedoubbas.library`

No active handler source is registered for this library.

Registered: **12**; fully: **0**, partial: **0**, stub: **0**, not implemented: **12**.

### Fully emulated (0)

None.

### Partially emulated (0)

None.

### Stub returning 0 (0)

None.

### Not implemented (12)

| LVO | Function |
| ---: | --- |
| -30 | `IEEEDPFix` |
| -36 | `IEEEDPFlt` |
| -42 | `IEEEDPCmp` |
| -48 | `IEEEDPTst` |
| -54 | `IEEEDPAbs` |
| -60 | `IEEEDPNeg` |
| -66 | `IEEEDPAdd` |
| -72 | `IEEEDPSub` |
| -78 | `IEEEDPMul` |
| -84 | `IEEEDPDiv` |
| -90 | `IEEEDPFloor` |
| -96 | `IEEEDPCeil` |

## `mathieeedoubtrans.library`

No active handler source is registered for this library.

Registered: **17**; fully: **0**, partial: **0**, stub: **0**, not implemented: **17**.

### Fully emulated (0)

None.

### Partially emulated (0)

None.

### Stub returning 0 (0)

None.

### Not implemented (17)

| LVO | Function |
| ---: | --- |
| -30 | `IEEEDPAtan` |
| -36 | `IEEEDPSin` |
| -42 | `IEEEDPCos` |
| -48 | `IEEEDPTan` |
| -54 | `IEEEDPSincos` |
| -60 | `IEEEDPSinh` |
| -66 | `IEEEDPCosh` |
| -72 | `IEEEDPTanh` |
| -78 | `IEEEDPExp` |
| -84 | `IEEEDPLog` |
| -90 | `IEEEDPPow` |
| -96 | `IEEEDPSqrt` |
| -102 | `IEEEDPTieee` |
| -108 | `IEEEDPFieee` |
| -114 | `IEEEDPAsin` |
| -120 | `IEEEDPAcos` |
| -126 | `IEEEDPLog10` |

## `mathieeesignbas.library`

No active handler source is registered for this library.

Registered: **12**; fully: **0**, partial: **0**, stub: **0**, not implemented: **12**.

### Fully emulated (0)

None.

### Partially emulated (0)

None.

### Stub returning 0 (0)

None.

### Not implemented (12)

| LVO | Function |
| ---: | --- |
| -30 | `IEEESPFix` |
| -36 | `IEEESPFlt` |
| -42 | `IEEESPCmp` |
| -48 | `IEEESPTst` |
| -54 | `IEEESPAbs` |
| -60 | `IEEESPNeg` |
| -66 | `IEEESPAdd` |
| -72 | `IEEESPSub` |
| -78 | `IEEESPMul` |
| -84 | `IEEESPDiv` |
| -90 | `IEEESPFloor` |
| -96 | `IEEESPCeil` |

## `mathieeesigntrans.library`

No active handler source is registered for this library.

Registered: **17**; fully: **0**, partial: **0**, stub: **0**, not implemented: **17**.

### Fully emulated (0)

None.

### Partially emulated (0)

None.

### Stub returning 0 (0)

None.

### Not implemented (17)

| LVO | Function |
| ---: | --- |
| -30 | `IEEESPAtan` |
| -36 | `IEEESPSin` |
| -42 | `IEEESPCos` |
| -48 | `IEEESPTan` |
| -54 | `IEEESPSincos` |
| -60 | `IEEESPSinh` |
| -66 | `IEEESPCosh` |
| -72 | `IEEESPTanh` |
| -78 | `IEEESPExp` |
| -84 | `IEEESPLog` |
| -90 | `IEEESPPow` |
| -96 | `IEEESPSqrt` |
| -102 | `IEEESPTieee` |
| -108 | `IEEESPFieee` |
| -114 | `IEEESPAsin` |
| -120 | `IEEESPAcos` |
| -126 | `IEEESPLog10` |

## `mathtrans.library`

No active handler source is registered for this library.

Registered: **17**; fully: **0**, partial: **0**, stub: **0**, not implemented: **17**.

### Fully emulated (0)

None.

### Partially emulated (0)

None.

### Stub returning 0 (0)

None.

### Not implemented (17)

| LVO | Function |
| ---: | --- |
| -30 | `SPAtan` |
| -36 | `SPSin` |
| -42 | `SPCos` |
| -48 | `SPTan` |
| -54 | `SPSincos` |
| -60 | `SPSinh` |
| -66 | `SPCosh` |
| -72 | `SPTanh` |
| -78 | `SPExp` |
| -84 | `SPLog` |
| -90 | `SPPow` |
| -96 | `SPSqrt` |
| -102 | `SPTieee` |
| -108 | `SPFieee` |
| -114 | `SPAsin` |
| -120 | `SPAcos` |
| -126 | `SPLog10` |

## `misc.resource`

No active handler source is registered for this library.

Registered: **2**; fully: **0**, partial: **0**, stub: **0**, not implemented: **2**.

### Fully emulated (0)

None.

### Partially emulated (0)

None.

### Stub returning 0 (0)

None.

### Not implemented (2)

| LVO | Function |
| ---: | --- |
| -6 | `AllocMiscResource` |
| -12 | `FreeMiscResource` |

## `potgo.resource`

No active handler source is registered for this library.

Registered: **3**; fully: **0**, partial: **0**, stub: **0**, not implemented: **3**.

### Fully emulated (0)

None.

### Partially emulated (0)

None.

### Stub returning 0 (0)

None.

### Not implemented (3)

| LVO | Function |
| ---: | --- |
| -6 | `AllocPotBits` |
| -12 | `FreePotBits` |
| -18 | `WritePotgo` |

## `ramdrive.device`

No active handler source is registered for this library.

Registered: **2**; fully: **0**, partial: **0**, stub: **0**, not implemented: **2**.

### Fully emulated (0)

None.

### Partially emulated (0)

None.

### Stub returning 0 (0)

None.

### Not implemented (2)

| LVO | Function |
| ---: | --- |
| -42 | `KillRAD0` |
| -48 | `KillRAD` |

## `rexxsyslib.library`

No active handler source is registered for this library.

Registered: **10**; fully: **0**, partial: **0**, stub: **0**, not implemented: **10**.

### Fully emulated (0)

None.

### Partially emulated (0)

None.

### Stub returning 0 (0)

None.

### Not implemented (10)

| LVO | Function |
| ---: | --- |
| -126 | `CreateArgString` |
| -132 | `DeleteArgString` |
| -138 | `LengthArgString` |
| -144 | `CreateRexxMsg` |
| -150 | `DeleteRexxMsg` |
| -156 | `ClearRexxMsg` |
| -162 | `FillRexxMsg` |
| -168 | `IsRexxMsg` |
| -450 | `LockRexxBase` |
| -456 | `UnlockRexxBase` |

## `timer.device`

Active handler source: [`trap_lib_timer.c`](../src/bridges/trap_lib_timer.c).

Registered: **5**; fully: **0**, partial: **1**, stub: **0**, not implemented: **4**.

### Fully emulated (0)

None.

### Partially emulated (1)

| LVO | Function |
| ---: | --- |
| -66 | `GetSysTime` |

### Stub returning 0 (0)

None.

### Not implemented (4)

| LVO | Function |
| ---: | --- |
| -42 | `AddTime` |
| -48 | `SubTime` |
| -54 | `CmpTime` |
| -60 | `ReadEClock` |

## `translator.library`

No active handler source is registered for this library.

Registered: **1**; fully: **0**, partial: **0**, stub: **0**, not implemented: **1**.

### Fully emulated (0)

None.

### Partially emulated (0)

None.

### Stub returning 0 (0)

None.

### Not implemented (1)

| LVO | Function |
| ---: | --- |
| -30 | `Translate` |

## `utility.library`

Active handler source: [`trap_lib_utility.c`](../src/bridges/trap_lib_utility.c).

Registered: **38**; fully: **12**, partial: **4**, stub: **0**, not implemented: **22**.

### Fully emulated (12)

| LVO | Function |
| ---: | --- |
| -30 | `FindTagItem` |
| -36 | `GetTagData` |
| -48 | `NextTagItem` |
| -90 | `TagInArray` |
| -138 | `SMult32` |
| -144 | `UMult32` |
| -150 | `SDivMod32` |
| -156 | `UDivMod32` |
| -162 | `Stricmp` |
| -168 | `Strnicmp` |
| -174 | `ToUpper` |
| -180 | `ToLower` |

### Partially emulated (4)

| LVO | Function |
| ---: | --- |
| -66 | `AllocateTagItems` |
| -72 | `CloneTagItems` |
| -78 | `FreeTagItems` |
| -102 | `CallHookPkt` |

### Stub returning 0 (0)

None.

### Not implemented (22)

| LVO | Function |
| ---: | --- |
| -42 | `PackBoolTags` |
| -54 | `FilterTagChanges` |
| -60 | `MapTags` |
| -84 | `RefreshTagItemClones` |
| -96 | `FilterTagItems` |
| -120 | `Amiga2Date` |
| -126 | `Date2Amiga` |
| -132 | `CheckDate` |
| -186 | `ApplyTagChanges` |
| -198 | `SMult64` |
| -204 | `UMult64` |
| -210 | `PackStructureTags` |
| -216 | `UnpackStructureTags` |
| -222 | `AddNamedObject` |
| -228 | `AllocNamedObjectA` |
| -234 | `AttemptRemNamedObject` |
| -240 | `FindNamedObject` |
| -246 | `FreeNamedObject` |
| -252 | `NamedObjectName` |
| -258 | `ReleaseNamedObject` |
| -264 | `RemNamedObject` |
| -270 | `GetUniqueID` |

## `workbench.library`

No active handler source is registered for this library.

Registered: **10**; fully: **0**, partial: **0**, stub: **0**, not implemented: **10**.

### Fully emulated (0)

None.

### Partially emulated (0)

None.

### Stub returning 0 (0)

None.

### Not implemented (10)

| LVO | Function |
| ---: | --- |
| -30 | `UpdateWorkbench` |
| -36 | `QuoteWorkbench` |
| -42 | `StartWorkbench` |
| -48 | `AddAppWindow` |
| -54 | `RemoveAppWindow` |
| -60 | `AddAppIconA` |
| -66 | `RemoveAppIcon` |
| -72 | `AddAppMenuItemA` |
| -78 | `RemoveAppMenuItem` |
| -90 | `WBInfo` |

## `lowlevel.library`

No active handler source is registered for this library.

Registered: **23**; fully: **0**, partial: **0**, stub: **0**, not implemented: **23**.

### Fully emulated (0)

None.

### Partially emulated (0)

None.

### Stub returning 0 (0)

None.

### Not implemented (23)

| LVO | Function |
| ---: | --- |
| -30 | `ReadJoyPort` |
| -36 | `GetLanguageSelection` |
| -42 | `lowlevelPrivate1` |
| -48 | `GetKey` |
| -54 | `QueryKeys` |
| -60 | `AddKBInt` |
| -66 | `RemKBInt` |
| -72 | `SystemControlA` |
| -78 | `AddTimerInt` |
| -84 | `RemTimerInt` |
| -90 | `StopTimerInt` |
| -96 | `StartTimerInt` |
| -102 | `ElapsedTime` |
| -108 | `AddVBlankInt` |
| -114 | `RemVBlankInt` |
| -120 | `lowlevelPrivate2` |
| -126 | `lowlevelPrivate3` |
| -132 | `SetJoyPortAttrsA` |
| -138 | `lowlevelPrivate4` |
| -144 | `lowlevelPrivate5` |
| -150 | `lowlevelPrivate6` |
| -156 | `lowlevelPrivate7` |
| -162 | `lowlevelPrivate8` |

## `nonvolatile.library`

No active handler source is registered for this library.

Registered: **7**; fully: **0**, partial: **0**, stub: **0**, not implemented: **7**.

### Fully emulated (0)

None.

### Partially emulated (0)

None.

### Stub returning 0 (0)

None.

### Not implemented (7)

| LVO | Function |
| ---: | --- |
| -30 | `GetCopyNV` |
| -36 | `FreeNVData` |
| -42 | `StoreNV` |
| -48 | `DeleteNV` |
| -54 | `GetNVInfo` |
| -60 | `GetNVList` |
| -66 | `SetNVProtection` |
