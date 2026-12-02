#pragma once
#include <stddef.h>
#include <stdint.h>

/* Rozmiar RAM 68k i przydatne adresy */
#define RAM_SIZE_DEFAULT_MB 16u
#define RAM_SIZE_MIN_MB 1u
#define RAM_SIZE_MAX_MB_68000_68010 16u
#define RAM_SIZE_MAX_MB_68020_PLUS 512u
#define RAM_SIZE_MAX_MB RAM_SIZE_MAX_MB_68020_PLUS
#define RAM_SIZE_DEFAULT_BYTES (RAM_SIZE_DEFAULT_MB * 1024u * 1024u)
#define AMIGA_MEMF_CHIP 0x00000002u
#define AMIGA_MEMF_FAST 0x00000004u
#define AMIGA_MEMF_CLEAR 0x00010000u
#define AMIGA_MEMF_LARGEST 0x00020000u
#define AMIGA_MEMF_TOTAL 0x00080000u
uint32_t        m68k_get_ram_size_bytes(void);
uint32_t        m68k_get_ram_size_megabytes(void);
uint32_t        m68k_get_usable_memory_limit(void);
uint32_t        m68k_get_heap_base(void);
uint32_t        m68k_get_heap_end(void);
int             m68k_is_heap_address(uint32_t addr);
void            m68k_get_ram_size_limits_megabytes(uint32_t* out_min_mb,
                                                   uint32_t* out_max_mb);
int             m68k_set_ram_size_megabytes(uint32_t mem_mb);
int             m68k_parse_ram_size_megabytes(const char* text, uint32_t* out_mem_mb);
const char*     m68k_get_cpu_name(void);
int             m68k_set_cpu_name(const char* cpu_name);
extern uint32_t g_m68k_ram_size_bytes;
#define RAM_SIZE (g_m68k_ram_size_bytes)
#define AMIGA_CHIP_RAM_END 0x00100000u
#define AMIGA_PRIMARY_AUTOCONFIG_BASE 0x00200000u
#define AMIGA_PRIMARY_AUTOCONFIG_END 0x00A00000u
#define VEC_BASE 0x00000000
#define BOOTSTRAP_PC 0x00000400
#define TRAP15_HANDLER 0x00000420
#define EXEC_TRAMPOLINE_XVS_LVO 0x000004A0u
#define EXEC_TRAMPOLINE_XFD_LVO 0x000004C0u
#define EXEC_TRAMPOLINE_XAD_LVO 0x00000520u
#define EXEC_TRAMPOLINE_ABS_CALL 0x00000580u
#define EXEC_TRAMPOLINE_XPK_LVO 0x000005A0u
#define BOOTBLOCK_ADDR 0x000A0000
#define HEAP_BASE 0x00200000u
/* Heap is 0x200000..0x600000. Do not shrink: XPK BZP2 packing alone reaches
   ~0x55ED90, i.e. it needs nearly the whole 4 MB. */
#define HEAP_SIZE 0x00400000u
#define EXEC_FAKE_BASE 0x00010000
#define GRAPHICS_FAKE_BASE 0x00012000
#define INTUITION_FAKE_BASE 0x00019000
#define DOS_FAKE_BASE 0x0001B000
#define UTILITY_FAKE_BASE 0x0001D000
#define LOCALE_FAKE_BASE 0x0001F000u
#define LOCALE_OBJECT_FAKE_BASE 0x00020000u
#define TIMER_FAKE_BASE 0x00022000u
/* Low-memory allocations must stay above fake vectors and library objects. */
#define HEAP_LOW_BASE (TIMER_FAKE_BASE + 0x00001000u)
/* Scratch region for short strings/tags built on the host side. */
#define HOST_SCRATCH_BASE 0x00014000u
#define HOST_SCRATCH_END 0x00018000u
#define HOST_SCRATCH_SIZE (HOST_SCRATCH_END - HOST_SCRATCH_BASE)
#define HOST_SCRATCH_LIB_NAME HOST_SCRATCH_BASE
#define HOST_SCRATCH_XFD_LIB_NAME 0x00014100u
#define HOST_SCRATCH_DOS_LIB_NAME 0x00014120u
#define HOST_SCRATCH_XAD_LIB_NAME 0x00014140u
#define HOST_SCRATCH_UTILITY_LIB_NAME 0x00014160u
#define HOST_SCRATCH_XPK_LIB_NAME 0x000141A0u
#define HOST_SCRATCH_LIB_NAME_CAPACITY 0x20u
#define HOST_SCRATCH_XFD_ERROR_TEXT 0x00014200u
#define HOST_SCRATCH_XFD_ERROR_TEXT_CAPACITY 0x100u
#define HOST_SCRATCH_XFD_PACKER_NAME 0x00014300u
#define HOST_SCRATCH_XFD_PACKER_NAME_CAPACITY 64u
#define HOST_SCRATCH_XPK_SUBLIB_PATH 0x00017500u
#define HOST_SCRATCH_XPK_SUBLIB_PATH_CAPACITY 0x80u
#define HOST_SCRATCH_AUX_LIB_NAME 0x00017800u
#define HOST_SCRATCH_AUX_LIB_NAME_CAPACITY 0x20u
#define EXEC_SETFUNCTION_THUNK_BASE 0x00017C00u
#define EXEC_SETFUNCTION_THUNK_SIZE 0x00000400u
/* Flow input staging base. Sits above the HUNK scratch region, which grows up
   from HEAP_BASE+HEAP_SIZE: at 0x700000 that region was only 1 MB and XFD (which
   pulls in ~90 slave libraries) silently loaded segments on top of the input
   buffer. 0x900000 gives the loader 3 MB and keeps every address inside legal
   Amiga RAM (below AMIGA_PRIMARY_AUTOCONFIG_END). */
#define EMU_FILE_INPUT_ADDR 0x00900000u
#define ADF_SECTOR_SIZE_BYTES 512u
#define ADF_BOOTBLOCK_SIZE_BYTES 1024u
#define EXEC_CALL_SP_XVS 0x0007FF00u
#define EXEC_CALL_SP_UTILITY_HOOK 0x000D0000u
#define EXEC_CALL_SP_LIBRARY_INIT 0x000E0000u
#define EXEC_CALL_SP_OTHER 0x000F0000u
#define LIB_NEG_RESERVE 0x00000600u
#define FLOW_ITERATION_GUARD_LIMIT 8192u

enum
{
    HUNK_LOAD_STATUS_NONE = 0,
    HUNK_LOAD_STATUS_OK = 1,
    HUNK_LOAD_STATUS_NOT_FOUND = 2,
    HUNK_LOAD_STATUS_FORMAT_UNSUPPORTED = 3,
    HUNK_LOAD_STATUS_IO_ERROR = 4,
    HUNK_LOAD_STATUS_LOAD_ERROR = 5
};

typedef struct
{
    uint32_t load_cursor;
    uint32_t load_start;
    uint32_t load_end;
    uint32_t seglist_bptr;
    uint32_t resident_addr;
    uint32_t rt_init_addr;
    uint8_t  resident_flags;
    uint32_t load_status;
} hunk_loader_state_t;

/* LVO xadmaster.library (docs/xad/ASM/lvo/xadmaster_lib.i) */
#define XAD_LVO_ALLOC_OBJECT -30
#define XAD_LVO_FREE_OBJECT -36
#define XAD_LVO_RECOG_FILE -42
#define XAD_LVO_GET_INFO -48
#define XAD_LVO_FREE_INFO -54
#define XAD_LVO_FILE_UNARC -60
#define XAD_LVO_DISK_UNARC -66
#define XAD_LVO_GET_ERROR_TEXT -72
#define XAD_LVO_GET_CLIENT_INFO -78
#define XAD_LVO_HOOK_ACCESS -84
#define XAD_LVO_CONVERT_DATES -90
#define XAD_LVO_CALC_CRC16 -96
#define XAD_LVO_CALC_CRC32 -102
#define XAD_LVO_ALLOC_VEC -108
#define XAD_LVO_COPY_MEM -114
#define XAD_LVO_HOOK_TAG_ACCESS -120
#define XAD_LVO_CONVERT_PROTECTION -126
#define XAD_LVO_GET_DISK_INFO -132
#define XAD_LVO_DISK_FILE_UNARC -138
#define XAD_LVO_GET_HOOK_ACCESS -144
#define XAD_LVO_FREE_HOOK_ACCESS -150
#define XAD_LVO_ADD_FILE_ENTRY -156
#define XAD_LVO_ADD_DISK_ENTRY -162
#define XAD_LVO_GET_FILENAME -168
#define XAD_LVO_CONVERT_NAME -174

#define XADCF_FILEARCHIVER (1u << 0)
#define XADCF_DISKARCHIVER (1u << 1)
#define XADCF_EXTERN (1u << 2)
#define XADCF_FILESYSTEM (1u << 3)
#define XADCF_NOCHECKSIZE (1u << 4)
#define XADCF_DATACRUNCHER (1u << 5)
#define XADCF_EXECRUNCHER (1u << 6)
#define XADCF_ADDRESSCRUNCHER (1u << 7)
#define XADCF_LINKER (1u << 8)

/* Kody usług do TRAP #15 (D0) */
enum
{
    SVC_EXEC_AllocMem = 0x1001,
    SVC_EXEC_FreeMem = 0x1002,
    SVC_EXEC_OpenLibrary = 0x1003,

    /* Wywołania wrappera XVS */
    SVC_XVS_RECOG_BOOT = 0x2001,
    SVC_XFD_SCAN_HOOK = 0x2002,
};

/* LVO xvs – UZUPEŁNIJ z Twojego Developer/lvo/xvs_lib.i
   (np. #define XVS_LVO_RECOG_BOOT  0xNN ) */
#define XVS_LVO_RECOG_BOOT -66

/* LVO xfdmaster.library (docs/xfd/ASM/lvo/xfdmaster_lib.i) */
#define XFD_LVO_ALLOC_BUFFER_INFO -30
#define XFD_LVO_FREE_BUFFER_INFO -36
#define XFD_LVO_ALLOC_SEGMENT_INFO -42
#define XFD_LVO_FREE_SEGMENT_INFO -48
#define XFD_LVO_RECOG_BUFFER -54
#define XFD_LVO_DECRUNCH_BUFFER -60
#define XFD_LVO_RECOG_SEGMENT -66
#define XFD_LVO_DECRUNCH_SEGMENT -72
#define XFD_LVO_GET_ERROR_TEXT -78
#define XFD_LVO_TEST_HUNK_STRUCTURE -84
#define XFD_LVO_TEST_HUNK_STRUCTURE_NEW -90
#define XFD_LVO_RELOCATE -96
#define XFD_LVO_TEST_HUNK_STRUCTURE_FLAGS -102
#define XFD_LVO_STRIP_HUNKS -108
#define XFD_LVO_ALLOC_OBJECT -114
#define XFD_LVO_FREE_OBJECT -120
#define XFD_LVO_RECOG_LINKER -126
#define XFD_LVO_UNLINK -132
#define XFD_LVO_SCAN_DATA -138
#define XFD_LVO_FREE_SCAN_LIST -144
#define XFD_LVO_OBJECT_TYPE -150
#define XFD_LVO_INIT_SCAN_HOOK -156

#define XFD_SCAN_HOOK_STUB_ADDR 0x00016140u

#define XFDOBJ_SEGMENTINFO 2
#define XFDOBJ_BUFFERINFO 1
#define XFDOBJ_LINKERINFO 3
#define XFDOBJ_SCANNODE 4
#define XFDOBJ_SCANHOOK 5

#define XFDSDF_USEEXTERN (1u << 0)
#define XFDSDF_SCANODD (1u << 1)

#define XFDERR_OK 0x0000
#define XFDERR_NOMEMORY 0x0001
#define XFDERR_NOSLAVE 0x0002
#define XFDERR_NOTSUPPORTED 0x0003
#define XFDERR_UNKNOWN 0x0004
#define XFDERR_NOSOURCE 0x0005
#define XFDERR_WRONGPASSWORD 0x0006
#define XFDERR_BADHUNK 0x0007
#define XFDERR_CORRUPTEDDATA 0x0008
#define XFDERR_MISSINGRESOURCE 0x0009
#define XFDERR_WRONGKEY 0x000A
#define XFDERR_BETTERCPU 0x000B
#define XFDERR_HOOKBREAK 0x000C
#define XFDERR_DOSERROR 0x000D
#define XFDERR_NOTARGET 0x000E
#define XFDERR_TARGETTOOSMALL 0x000F
#define XFDERR_TARGETNOTSUPPORTED 0x0010
#define XFDERR_UNDEFINEDHUNK 0x1000
#define XFDERR_NOHUNKHEADER 0x1001
#define XFDERR_BADEXTTYPE 0x1002
#define XFDERR_BUFFERTRUNCATED 0x1003
#define XFDERR_WRONGHUNKAMOUNT 0x1004
#define XFDERR_NOOVERLAYS 0x1005
#define XFDERR_UNSUPPORTEDHUNK 0x2000
#define XFDERR_BADRELMODE 0x2001

/* LVO xpkmaster.library (docs/xpk/Include/FD/xpkmaster_lib.fd) */
#define XPK_LVO_EXAMINE -36
#define XPK_LVO_PACK -42
#define XPK_LVO_UNPACK -48
#define XPK_LVO_OPEN -54
#define XPK_LVO_READ -60
#define XPK_LVO_WRITE -66
#define XPK_LVO_SEEK -72
#define XPK_LVO_CLOSE -78
#define XPK_LVO_QUERY -84
#define XPK_LVO_ALLOC_OBJECT -90
#define XPK_LVO_FREE_OBJECT -96
#define XPK_LVO_PRINT_FAULT -102
#define XPK_LVO_FAULT -108
#define XPK_LVO_PASS_REQUEST -114

#define XPK_TagBase (0x80000000u + ((uint32_t)'X' << 8) + (uint32_t)'P')
#define XPK_XTAG(a) (XPK_TagBase + (a))
#define XPK_PackersQuery XPK_XTAG(0x32)
#define XPK_PackerQuery XPK_XTAG(0x33)
#define XPK_ModeQuery XPK_XTAG(0x34)
#define XPK_InName XPK_XTAG(0x01)
#define XPK_InBuf XPK_XTAG(0x03)
#define XPK_InLen XPK_XTAG(0x20)
#define XPK_OutName XPK_XTAG(0x10)
#define XPK_OutBuf XPK_XTAG(0x12)
#define XPK_GetOutBuf XPK_XTAG(0x13)
#define XPK_OutBufLen XPK_XTAG(0x21)
#define XPK_GetOutLen XPK_XTAG(0x22)
#define XPK_GetOutBufLen XPK_XTAG(0x23)
#define XPK_Password XPK_XTAG(0x24)
#define XPK_GetError XPK_XTAG(0x25)
#define XPK_ChunkHook XPK_XTAG(0x29)
#define XPK_PackMethod XPK_XTAG(0x2A)
#define XPK_ChunkSize XPK_XTAG(0x2B)
#define XPK_PackMode XPK_XTAG(0x2C)
#define XPK_FileName XPK_XTAG(0x30)
#define XPK_PassRequest XPK_XTAG(0x42)
#define XPKIF_NEEDPASSWD 0x00004000u
#define XPK_Preferences XPK_XTAG(0x43)
#define XPK_ChunkReport XPK_XTAG(0x44)

#define XPKPROG_START 1u
#define XPKPROG_MID 2u
#define XPKPROG_END 3u

#define XPK_PROGRESS_STUB_ADDR 0x00016100u
#define XPK_PROGRESS_HOOK_ADDR 0x00016110u

#define XPKOBJ_PACKERLIST 3u
#define XPK_MAX_PACKERS 100u
#define XPKERR_OK 0

/* LVO FileID.library (docs/fileid/FileID_Library/include/fd/FileID_lib.fd) */
#define FILEID_LVO_ALLOC_FILE_INFO -30
#define FILEID_LVO_FREE_FILE_INFO -36
#define FILEID_LVO_IDENTIFY -42
#define FILEID_LVO_IDENTIFY_FROM_NAME -48
#define FILEID_LVO_GET_HIGH_ID -54
#define FILEID_LVO_GET_ID_STRING -60

#define FILEID_FILEINFO_DESCRIPTION_OFF 0u
#define FILEID_FILEINFO_ID_OFF 4u
#define FILEID_FILEINFO_GLOBAL_CLASS_OFF 6u
#define FILEID_FILEINFO_SIZE 12u
#define FILEID_DESCRIPTION_SIZE 36u
#define FILEID_IDENTIFY_BUFFER_SIZE 1200u
#define FILEID_BRIDGE_ERROR (-100)

/* LVO Idm.library (IdM/Identification Master) */
#define IDM_LVO_ALLOC_INFO -30
#define IDM_LVO_FREE_INFO -36
#define IDM_LVO_IDENTIFY -42
#define IDM_LVO_GET_TYPE_LIST -66
#define IDM_LVO_FREE_TYPE_LIST -72

#define IDM_INFO_SIZE 0x410u
#define IDM_INFO_MARKER 0x496E6621u
#define IDM_INFO_STATUS_OFF 4u
#define IDM_INFO_DESCRIPTION_OFF 0x0Cu
#define IDM_INFO_INLINE_DESCRIPTION_OFF 0x10u
#define IDM_IDENTIFY_BUFFER_SIZE 2048u
#define IDM_DESCRIPTION_SIZE 128u
#define IDM_MAX_TYPES 4096u
#define IDM_BRIDGE_ERROR (-100)

/* Globalne symbole z innych modułów */
extern uint8_t* g_ram;
extern uint32_t g_xvs_base;
extern uint32_t g_fileid_base;
extern uint32_t g_idm_base;
extern uint32_t g_trap15_hits;
extern uint32_t g_openlibrary_calls;
extern uint32_t g_openlibrary_success;
extern uint32_t g_exec_stop_pc;
extern uint32_t g_exec_stop_hits;
extern uint32_t g_exec_stop_last_hit_pc;
extern int      g_unimplemented_lvo_hit;
extern uint32_t g_last_exec_pc;
extern uint32_t g_prev_exec_pc;
extern uint32_t g_hunk_load_start;
extern uint32_t g_hunk_load_end;
extern uint32_t g_xvs_seglist_bptr;
extern uint32_t g_xvs_resident_addr;
extern uint32_t g_xvs_rt_init_addr;
extern uint8_t  g_xvs_resident_flags;
extern uint32_t g_last_alloc_addr;
extern int      g_trace_enabled;
extern int      g_verbose_enabled;
extern int      g_debug_scan_enabled;
extern int      g_ignore_missing_lvo;
extern int      g_no_max_cycles;
extern uint32_t g_max_cycles_override;
extern char     g_output_dir_host[1024];
extern char     g_amiga_root_host[1024];
extern uint32_t g_xfdmaster_base;
extern uint32_t g_xadmaster_base;
extern uint32_t g_xpkmaster_base;
extern uint32_t g_xad_progress_heartbeat;
extern int      g_xad_progress_silent;
extern uint32_t g_exe_cli_arg_ptr;
extern uint32_t g_exe_cli_arg_len;
extern uint32_t g_exe_stack_size;
extern char     g_exe_command_name[64];
extern char     g_active_flow_name[16];

typedef struct
{
    uint8_t  valid;
    int32_t  result_code;
    uint8_t  boot_type;
    uint8_t  dos_type;
    uint8_t  checksum_ok;
    uint32_t name_ptr;
    char     name[128];
} xvs_boot_report_t;

extern xvs_boot_report_t g_last_boot_report;

typedef struct
{
    uint8_t  valid;
    int32_t  result_code;
    uint32_t sector_key;
    uint8_t  sector_type;
    uint32_t name_ptr;
    char     name[128];
} xvs_sector_report_t;

extern xvs_sector_report_t g_last_sector_report;

typedef struct
{
    uint8_t  valid;
    int32_t  result_code;
    uint32_t file_len;
    uint8_t  file_type;
    uint8_t  modified_flag;
    uint8_t  error_code;
    uint32_t name_ptr;
    uint32_t fixed_ptr;
    uint32_t fixed_len;
    char     name[128];
} xvs_file_report_t;

extern xvs_file_report_t g_last_file_report;

typedef struct
{
    uint32_t source_ptr_68k;
    uint32_t source_len;
    uint32_t target_ptr_68k;
    uint32_t target_len;
    uint32_t mem_flags;
} xfd_buffer_io_t;

typedef struct
{
    /* valid=1 means result fields come from completed library call path.
       recognized=1 means source format was recognized by the library. */
    uint8_t  valid;
    uint8_t  recognized;
    uint16_t error_code;
    uint16_t packer_flags;
    uint32_t target_len;
    uint32_t final_len;
    uint32_t decr_address;
    uint32_t jump_address;
    uint32_t unlink_part1_ptr_68k;
    uint32_t unlink_part1_len;
    uint32_t unlink_part2_ptr_68k;
    uint32_t unlink_part2_len;
    char     packer_name[128];
} xfd_buffer_result_t;

typedef struct
{
    uint8_t  valid;
    uint8_t  recognized;
    uint16_t error_code;
    uint16_t packer_flags;
    uint16_t reserved;
    uint32_t seglist_bptr;
    char     packer_name[128];
} xfd_segment_result_t;

typedef struct
{
    uint32_t node_ptr_68k;
    uint32_t data_ptr_68k;
    uint32_t data_len;
    uint16_t packer_flags;
    char     packer_name[128];
} xfd_scan_node_info_t;

typedef struct
{
    uint32_t             total_bytes;
    uint32_t             remaining_bytes;
    xfd_scan_node_info_t latest_match;
    uint8_t              latest_match_valid;
} xfd_scan_hook_event_t;

typedef int (*xfd_scan_hook_callback_t)(const xfd_scan_hook_event_t* event,
                                        void*                        user_ctx);

typedef struct
{
    uint8_t  valid;
    uint8_t  truncated;
    uint16_t error_code;
    uint32_t match_count;
} xfd_scan_data_result_t;

typedef struct
{
    /* valid=1 means result fields come from completed library call path.
       recognized=1 means source format was recognized by the library. */
    uint8_t  valid;
    uint8_t  recognized;
    uint16_t reserved;
    uint32_t client_ptr;
    uint16_t client_version;
    uint16_t master_version;
    uint16_t archiver_version;
    uint16_t archiver_revision;
    uint32_t recog_size;
    uint32_t flags;
    uint32_t identifier;
    uint32_t error_code;
    char     archiver_name[128];
} xad_recog_result_t;

typedef struct
{
    uint8_t  valid;
    uint8_t  success;
    uint8_t  used_file_unarc;
    uint8_t  used_disk_unarc;
    uint8_t  used_disk_file_unarc;
    uint8_t  reserved0;
    uint8_t  reserved1;
    uint8_t  reserved2;
    uint32_t error_code;
    uint32_t output_ptr_68k;
    uint32_t output_len;
    uint32_t output_entries;
} xad_decrunch_result_t;

typedef struct
{
    /* valid=1 means xadGetInfo transport completed (recognized may still be 0).
     */
    uint8_t  valid;
    uint8_t  recognized;
    uint8_t  reserved0;
    uint8_t  reserved1;
    uint32_t error_code;
    uint32_t ai_flags;
    uint32_t client_flags;
    char     client_name[128];
} xad_getinfo_probe_result_t;

typedef struct
{
    uint32_t address;
    uint32_t next;
    uint16_t version;
    uint16_t master_version;
    uint16_t client_version;
    uint16_t client_revision;
    uint32_t recog_size;
    uint32_t flags;
    uint32_t identifier;
    char     archiver_name[128];
} xad_client_info_t;

typedef struct
{
    uint32_t entry_number;
    uint32_t flags;
    uint32_t size;
    char     name[384];
} xad_file_entry_info_t;

typedef struct
{
    uint32_t ai_ptr;
    uint32_t file_info_ptr;
    uint32_t last_outpos;
    uint32_t start_client_ptr;
    uint8_t  used_diskinfo;
    uint8_t  reserved0;
    uint8_t  reserved1;
    uint8_t  reserved2;
} xad_file_extract_session_t;

typedef struct
{
    uint8_t  valid;
    int32_t  error_code;
    uint32_t packer_count;
    char     packer_names[XPK_MAX_PACKERS][8];
} xpk_query_result_t;

typedef struct
{
    uint8_t  valid;
    int32_t  error_code;
    uint32_t flags;
    uint32_t max_chunk;
    uint32_t def_chunk;
    uint16_t def_mode;
    char     packer_name[8];
    char     long_name[48];
    char     description[128];
} xpk_packer_info_t;

typedef struct
{
    uint8_t  valid;
    int32_t  error_code;
    uint32_t upto;
    uint32_t flags;
    uint32_t pack_memory;
    uint32_t unpack_memory;
    uint32_t pack_speed;
    uint32_t unpack_speed;
    uint16_t ratio_tenths_percent;
    uint16_t chunk_size_kb;
    char     description[16];
} xpk_mode_info_t;

typedef struct
{
    uint8_t  valid;
    int32_t  error_code;
    uint32_t type;
    uint32_t unpacked_len;
    uint32_t packed_len;
    uint32_t next_chunk_len;
    uint32_t unpacked_cur;
    uint32_t packed_cur;
    uint32_t packer_id;
    char     packer_name[8];
    uint16_t sub_version;
    uint16_t master_version;
    uint32_t flags;
    int32_t  ratio_tenths_percent;
} xpk_file_info_t;

typedef struct
{
    int32_t  result_code;
    uint16_t id;
    uint16_t global_file_class;
    char     description[FILEID_DESCRIPTION_SIZE];
} fileid_result_t;

typedef struct
{
    int32_t result_code;
    char    description[IDM_DESCRIPTION_SIZE];
} idm_result_t;

typedef struct
{
    unsigned index;
    char     description[IDM_DESCRIPTION_SIZE];
} idm_type_info_t;

/* Shared tracing/helpers */
void print_trace(const char* fmt, ...);
void read_68k_cstr_safe(uint32_t addr, char* out, size_t out_size);

/* Shared 68k memory helpers */
uint16_t    m68k_mem_rd16be_at(uint32_t addr);
uint32_t    m68k_mem_rd32be_at(uint32_t addr);
void        m68k_mem_wr16be_at(uint32_t addr, uint16_t value);
void        m68k_mem_wr32be_at(uint32_t addr, uint32_t value);
uint16_t    m68k_mem_rd16be_ptr(const uint8_t* p);
uint32_t    m68k_mem_rd32be_ptr(const uint8_t* p);
void        m68k_mem_wr16be_ptr(uint8_t* p, uint16_t value);
void        m68k_mem_wr32be_ptr(uint8_t* p, uint32_t value);
uint32_t    write_68k_cstr_limited(uint32_t addr, uint32_t capacity,
                                   const char* text);
int         ptr_in_ram_range(uint32_t ptr, uint32_t size);
int         m68k_is_legal_memory_range(uint32_t ptr, uint32_t size);
int         m68k_lib_get_version_from_base(uint32_t base, uint16_t* out_ver,
                                           uint16_t* out_rev);
int         m68k_lib_get_id_string_from_base(uint32_t base, char* out, size_t out_size);
uint32_t    load_hunk_buffer_into_68k(const uint8_t* buffer, size_t length,
                                      const char* trace_name);
uint32_t    load_hunk_buffer_into_68k_lowmem(const uint8_t* buffer, size_t length,
                                             const char* trace_name);
uint32_t    load_hunk_buffer_into_68k_exec_alloc(const uint8_t* buffer,
                                                 size_t         length,
                                                 const char*    trace_name);
uint32_t    load_hunk_library_into_68k(const char* path);
uint32_t    load_hunk_library_into_68k_lowmem(const char* path);
uint32_t    load_hunk_library_into_68k_exec_alloc(const char* path);
uint32_t    load_xvs_library_into_68k(const char* path);
int         hunk_build_loadseg_file_from_seglist(uint32_t  seglist_bptr,
                                                 uint8_t** out_buffer,
                                                 size_t*   out_length);
uint32_t    hunk_get_last_load_status(void);
const char* hunk_get_last_load_status_text(void);
void        hunk_save_loader_state(hunk_loader_state_t* out_state);
void        hunk_restore_loader_state(const hunk_loader_state_t* state);

/* API musashi_core */
int      m68k_embed_init(void);
void     m68k_embed_shutdown(void);
void     run_until_stop_marker(void);
void     run_until_rts(void);
void     exec_heap_guard_reset(void);
void     shim_heap_full_reset(void);
uint32_t exec_get_avail_mem(uint32_t flags);
void     hunk_loader_reset_cursor(void);
int      exec_heap_guard_add(uint32_t addr, uint32_t size, const char* owner);
int      exec_heap_guard_get_overlap_end(uint32_t addr, uint32_t size,
                                         uint32_t* out_end);
void     exec_heap_guard_remove(uint32_t addr, uint32_t size);
void     exec_reset_setfunction_state(void);
void     exec_private_pool_reset(void);
int32_t  svc_create_private_pool(uint32_t mem_flags, uint32_t puddle_size,
                                 uint32_t thresh_size);
int32_t  svc_delete_private_pool(uint32_t pool_addr);
int32_t  svc_alloc_pooled(uint32_t pool_addr, uint32_t size);
int32_t  svc_free_pooled(uint32_t pool_addr, uint32_t addr, uint32_t size);

/* API xvs_bridge */
int      xvs_init_library(void);
int      xvs_recognize_bootblock(uint32_t buf_68k, uint32_t len);
void     xvs_clear_last_boot_report(void);
int      xvs_check_sector(uint32_t sector_buf_68k, uint32_t sector_key);
void     xvs_clear_last_sector_report(void);
int      xvs_check_file(uint32_t file_buf_68k, uint32_t file_len);
void     xvs_clear_last_file_report(void);
void     xvs_install_bootblock(uint32_t bootblock_buf_68k, uint32_t boottype,
                               uint32_t dostype);
int      xvs_repair_sector(void);
int      xvs_repair_file(void);
int      xvs_get_library_version(uint16_t* out_ver, uint16_t* out_rev);
uint32_t xvs_create_virus_list(uint32_t list_type);
void     xvs_free_virus_list(uint32_t virus_list_ptr);
void     xvs_release_cached_objects(void);

/* API xfd_bridge */
int      xfd_init_library(void);
uint32_t xfd_get_min_buffer_size(void);
void     xfd_clear_last_buffer_report(void);
int      xfd_recog_buffer(const xfd_buffer_io_t* io, xfd_buffer_result_t* out);
int      xfd_decrunch_buffer(const xfd_buffer_io_t* io, xfd_buffer_result_t* out);
int      xfd_recog_segment(uint32_t seglist_bptr, xfd_segment_result_t* out);
int      xfd_decrunch_segment(uint32_t seglist_bptr, xfd_segment_result_t* out);
int      xfd_recog_linker(const xfd_buffer_io_t* io, xfd_buffer_result_t* out);
int      xfd_unlink_buffer(const xfd_buffer_io_t* io, xfd_buffer_result_t* out);
int      xfd_scan_data(const xfd_buffer_io_t* io, uint16_t scan_flags,
                       xfd_scan_node_info_t* out_nodes, size_t capacity,
                       xfd_scan_data_result_t*  out_result,
                       xfd_scan_hook_callback_t hook_cb, void* hook_user_ctx);
int      xfd_test_hunk_structure_new(uint32_t source_ptr_68k, uint32_t source_len,
                                     uint16_t* out_error_code);
int      xfd_get_error_text(uint16_t err_code, char* out, size_t out_size);
int      xfd_handle_scan_hook(uint32_t hook_ptr_68k);
void     xfd_set_password(const char* password);
void     xfd_set_decrunch_max_cycles(uint32_t max_cycles);
uint32_t xfd_get_decrunch_max_cycles(void);
int      xfd_was_decrunch_budget_exhausted(void);

/* API xad_bridge */
int  xad_init_library(void);
void xad_set_password(const char* password);
int  xad_recog_file(uint32_t source_ptr_68k, uint32_t source_len,
                    xad_recog_result_t* out);
int  xad_decrunch_buffer(uint32_t source_ptr_68k, uint32_t source_len,
                         const char* source_path, const char* output_path,
                         uint32_t selected_entry, const char* selected_file,
                         xad_decrunch_result_t* out);
int  xad_probe_getinfo(uint32_t source_ptr_68k, uint32_t source_len,
                       const char* source_path, xad_getinfo_probe_result_t* out);
int  xad_dump_archive_info(uint32_t source_ptr_68k, uint32_t source_len,
                           const char* source_path, int verbose_output);
int  xad_get_error_text(uint32_t err_code, char* out, size_t out_size);
int  xad_get_client_list(xad_client_info_t* out, size_t capacity,
                         size_t* out_count);
int  xad_list_file_entries(uint32_t source_ptr_68k, uint32_t source_len,
                           const char* source_path, xad_file_entry_info_t* out,
                           size_t capacity, size_t* out_count);
int  xad_open_file_extract_session(uint32_t source_ptr_68k, uint32_t source_len,
                                   const char*                 source_path,
                                   xad_file_extract_session_t* out_session);
int  xad_list_file_entries_from_session(
     const xad_file_extract_session_t* session, xad_file_entry_info_t* out,
     size_t capacity, size_t* out_count);
int  xad_extract_file_entry_from_session(xad_file_extract_session_t* session,
                                         uint32_t                    entry_number,
                                         uint32_t*                   out_ptr_68k,
                                         uint32_t*                   out_len);
void xad_close_file_extract_session(xad_file_extract_session_t* session);
int  xad_extract_file_entry_to_memory(uint32_t    source_ptr_68k,
                                      uint32_t    source_len,
                                      const char* source_path,
                                      uint32_t    entry_number,
                                      uint32_t* out_ptr_68k, uint32_t* out_len,
                                      char* out_name, size_t out_name_size);

/* API xpk_bridge */
int  xpk_init_library(void);
void xpk_set_password(const char* password);
void xpk_note_password_request(void);
int  xpk_query_packers(xpk_query_result_t* out);
int  xpk_query_packer_info(const char* packer_name, xpk_packer_info_t* out);
int  xpk_query_mode_info(const char* packer_name, uint32_t mode,
                         xpk_mode_info_t* out);
int  xpk_examine_file(const char* amiga_input_path, xpk_file_info_t* out);
int  xpk_get_last_error_text(char* out, size_t out_size);
int  xpk_pack_buffer(uint32_t in_ptr, uint32_t in_len, const char* source_name,
                     const char* method, uint32_t pack_mode, uint32_t out_ptr,
                     uint32_t out_capacity, uint32_t* out_len,
                     int32_t* out_error_code);
int  xpk_pack_buffer_stream(uint32_t in_ptr, uint32_t in_len, const char* method,
                            uint32_t pack_mode, uint32_t out_ptr,
                            uint32_t out_capacity, uint32_t* out_len,
                            int32_t* out_error_code);
int  xpk_pack_file(const char* amiga_input_path, const char* amiga_output_path,
                   const char* method, uint32_t pack_mode,
                   int32_t* out_error_code);
int  xpk_pack_file_stream(const char* amiga_input_path,
                          const char* amiga_output_path, const char* method,
                          uint32_t pack_mode, int32_t* out_error_code);
int  xpk_pack_named_input_buffer(const char* amiga_input_path,
                                 const char* method, uint32_t pack_mode,
                                 uint32_t out_ptr, uint32_t out_capacity,
                                 uint32_t* out_len, int32_t* out_error_code);
int  xpk_unpack_file(const char* amiga_input_path, const char* amiga_output_path,
                     int32_t* out_error_code);
int  xpk_unpack_file_stream(const char* amiga_input_path,
                            const char* amiga_output_path,
                            int32_t*    out_error_code);
int  xpk_unpack_buffer(uint32_t in_ptr, uint32_t in_len, uint32_t out_ptr,
                       uint32_t out_capacity, uint32_t* out_len,
                       int32_t* out_error_code);
void xpk_progress_console_begin(int is_unpack);
void xpk_progress_console_finalize(int success);
void xpk_progress_set_file_hint(const char* file_path);

/* API fileid_bridge */
int  fileid_init_library(void);
void fileid_cleanup(void);
int  fileid_identify_from_name(const char* name, fileid_result_t* out);
int  fileid_identify_from_buffer(const char* path, fileid_result_t* out);
int  fileid_get_high_id(int32_t* out_high_id);
int  fileid_get_id_string(int32_t id, char* out, size_t out_size);

/* API idm_bridge */
int  idm_init_library(void);
void idm_cleanup(void);
int  idm_identify_from_buffer(const char* path, idm_result_t* out);
int  idm_get_type_list(idm_type_info_t* out, size_t capacity,
                       size_t* out_count);

/* DOS CLI helpers for exe flow */
void     dos_set_cli_args(const char* args);
void     dos_cleanup_runtime(void);
int      dos_set_current_dir_host_path(const char* host_path);
uint32_t dos_get_current_dir_bptr_68k(void);
void     dos_finish_stdout_line(void);
uint32_t dos_get_cli_args_ptr_68k(uint32_t* out_len);
uint32_t dos_get_stdin_bptr_68k(void);
uint32_t dos_get_stdout_bptr_68k(void);
int      exec_prepare_exe_process(void);
void     exec_prepare_exe_startup_packet(void);
uint32_t exec_get_exe_startup_packet_addr(void);
uint32_t exec_get_exe_startup_packet_bptr(void);
int      exec_set_openlibrary_failure_reporting(int enabled);
void     exec_close_all_tracked_libraries(void);
