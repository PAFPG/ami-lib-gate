#include "adf_io.h"
#include "adf/layout_offsets.h"
#include "shim_api.h"
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "host_platform.h"

#define ADF_SECTOR_SIZE_INTERNAL 512u
#define ADF_NUM_SECTORS_DD 1760u
#define ADF_NUM_SECTORS_HD 3520u
#define ADF_ROOTBLOCK_SECTOR_DD 880u
#define ADF_ROOTBLOCK_SECTOR_HD 1760u
#define ADF_HASH_TABLE_SIZE 72u
#define ADF_MAX_NAME_LENGTH 30u
#define ADF_MAX_PATH_LENGTH 1024u
#define ADF_OFS_DATA_SIZE 488u

#define ADF_OFF_BOOTBLOCK_ROOTBLOCK_PTR 8u

#define ADF_HASH_ENTRY_SIZE 4u

#define ADF_MAX_COMMENT_LENGTH 79u

#define ADF_FN_OK 0
#define ADF_FN_FAIL -1

#define ADF_T_HEADER 2u
#define ADF_T_DATA 8u
#define ADF_T_LIST 16u

#define ADF_ST_ROOT 1u
#define ADF_ST_DIR 2u
#define ADF_ST_FILE 0xFFFFFFFDu

enum
{
    ADF_SECTOR_UNRECOGNIZED = 0,
    ADF_SECTOR_IS_OFS_DATA = 30,
    ADF_SECTOR_IS_DIR_HEADER = 31,
    ADF_SECTOR_IS_FILE_EXTENSION_BLOCK = 32,
    ADF_SECTOR_IS_FILE_HEADER = 34,
    ADF_SECTOR_IS_ROOTBLOCK = 35,
    ADF_SECTOR_IS_BOOTBLOCK = 39
};

typedef struct
{
    uint32_t* array;
    size_t    size;
    size_t    capacity;
} DynamicArray;

typedef struct
{
    char     name[ADF_MAX_NAME_LENGTH + 1u];
    char     path[ADF_MAX_PATH_LENGTH + 1u];
    uint32_t header_key;
    uint32_t parent;
    uint32_t byte_size;
    uint32_t sector;
    int      is_dir;
} DirectoryEntry;

typedef struct
{
    DirectoryEntry* array;
    size_t          size;
    size_t          capacity;
} DirectoryEntries;

typedef struct
{
    int show_sectors;
    int show_header;
    int show_first_data;
    int show_parent;
    int show_chain;
    int show_crc;
    int show_entropy;
    int show_date;
    int show_flags;
    int show_comment;
    int show_deleted;
    int show_orphans;
    int show_path;
} DirFlags;

typedef struct
{
    uint8_t* data;
    size_t   filesize;
    size_t   num_sectors;
    int      is_ffs;
    int      is_intl;
    int      rootblock_sector;
} ADF_File;

typedef struct
{
    uint32_t     target_sector;
    DynamicArray owners;
} BlockReferenceEntry;

typedef struct
{
    BlockReferenceEntry* items;
    size_t               size;
    size_t               capacity;
} BlockReferenceList;

typedef struct
{
    ADF_ParseIssue* items;
    size_t          size;
    size_t          capacity;
} ADF_ParseIssueList;

static double adf_now_ms(void) {
    static LARGE_INTEGER freq;
    static int           freq_ready = 0;
    LARGE_INTEGER        counter;

    if (!freq_ready) {
        QueryPerformanceFrequency(&freq);
        freq_ready = 1;
    }
    QueryPerformanceCounter(&counter);
    return ((double)counter.QuadPart * 1000.0) / (double)freq.QuadPart;
}

static uint32_t adf_read_be32(const uint8_t* ptr) {
    return ((uint32_t)ptr[0] << 24) | ((uint32_t)ptr[1] << 16) |
           ((uint32_t)ptr[2] << 8) | ((uint32_t)ptr[3]);
}

static uint8_t adf_intl_toupper_local(const uint8_t c) {
    return (c >= 'a' && c <= 'z') || (c >= 224 && c <= 254 && c != 247)
               ? (uint8_t)(c - ('a' - 'A'))
               : c;
}

static uint8_t adf_toupper_local(const uint8_t c) {
    return (c >= 'a' && c <= 'z') ? (uint8_t)(c - ('a' - 'A')) : c;
}

static uint8_t adf_hash_name_local(const char* name, int use_intl) {
    uint32_t hash;
    uint32_t len;
    uint32_t i;

    if (!name)
        return 0u;

    len = (uint32_t)strlen(name);
    hash = len;
    for (i = 0u; i < len; i++) {
        hash *= 13u;
        hash += use_intl ? adf_intl_toupper_local((uint8_t)name[i])
                         : adf_toupper_local((uint8_t)name[i]);
        hash &= 0x7ffu;
    }
    return (uint8_t)(hash % ADF_HASH_TABLE_SIZE);
}

static uint32_t adf_pack_expected_actual_hash(uint8_t expected_bucket,
                                              uint8_t actual_bucket) {
    return (uint32_t)expected_bucket | ((uint32_t)actual_bucket << 8);
}

static int adf_sector_bytes_non_zero(const uint8_t* sector_data, size_t offset,
                                     size_t length) {
    size_t i;

    if (!sector_data || length == 0u)
        return 0;
    for (i = 0u; i < length; i++) {
        if (sector_data[offset + i] != 0u)
            return 1;
    }
    return 0;
}

static int adf_root_unused_not_zero(const uint8_t* sector_data) {
    if (!sector_data)
        return 0;

    return adf_read_be32(sector_data +
                         offsetof(ADF_RootBlockLayout, header_key)) != 0u ||
           adf_read_be32(sector_data + offsetof(ADF_RootBlockLayout, high_seq)) !=
               0u ||
           adf_read_be32(sector_data +
                         offsetof(ADF_RootBlockLayout, first_data)) != 0u ||
           adf_sector_bytes_non_zero(
               sector_data, offsetof(ADF_RootBlockLayout, UNUSED1),
               sizeof(((ADF_RootBlockLayout*)0)->UNUSED1)) ||
           adf_sector_bytes_non_zero(
               sector_data, offsetof(ADF_RootBlockLayout, UNUSED2),
               sizeof(((ADF_RootBlockLayout*)0)->UNUSED2)) ||
           adf_sector_bytes_non_zero(
               sector_data, offsetof(ADF_RootBlockLayout, UNUSED3),
               sizeof(((ADF_RootBlockLayout*)0)->UNUSED3)) ||
           adf_read_be32(sector_data +
                         offsetof(ADF_RootBlockLayout, next_hash)) != 0u ||
           adf_read_be32(sector_data +
                         offsetof(ADF_RootBlockLayout, parent_dir)) != 0u;
}

static int adf_userdir_unused_not_zero(const uint8_t* sector_data) {
    if (!sector_data)
        return 0;

    return adf_sector_bytes_non_zero(
               sector_data, offsetof(ADF_DirectoryHeaderLayout, UNUSED1),
               sizeof(((ADF_DirectoryHeaderLayout*)0)->UNUSED1)) ||
           adf_sector_bytes_non_zero(
               sector_data, offsetof(ADF_DirectoryHeaderLayout, UNUSED2),
               sizeof(((ADF_DirectoryHeaderLayout*)0)->UNUSED2)) ||
           adf_sector_bytes_non_zero(
               sector_data, offsetof(ADF_DirectoryHeaderLayout, UNUSED3),
               sizeof(((ADF_DirectoryHeaderLayout*)0)->UNUSED3)) ||
           adf_sector_bytes_non_zero(
               sector_data, offsetof(ADF_DirectoryHeaderLayout, UNUSED4),
               sizeof(((ADF_DirectoryHeaderLayout*)0)->UNUSED4)) ||
           adf_sector_bytes_non_zero(
               sector_data, offsetof(ADF_DirectoryHeaderLayout, UNUSED5),
               sizeof(((ADF_DirectoryHeaderLayout*)0)->UNUSED5)) ||
           adf_sector_bytes_non_zero(
               sector_data, offsetof(ADF_DirectoryHeaderLayout, UNUSED6),
               sizeof(((ADF_DirectoryHeaderLayout*)0)->UNUSED6));
}

static int adf_fileheader_unused_not_zero(const uint8_t* sector_data) {
    if (!sector_data)
        return 0;

    return adf_read_be32(sector_data +
                         offsetof(ADF_FileHeaderLayout, data_size)) != 0u ||
           adf_sector_bytes_non_zero(
               sector_data, offsetof(ADF_FileHeaderLayout, UNUSED1),
               sizeof(((ADF_FileHeaderLayout*)0)->UNUSED1)) ||
           adf_sector_bytes_non_zero(
               sector_data, offsetof(ADF_FileHeaderLayout, UNUSED2),
               sizeof(((ADF_FileHeaderLayout*)0)->UNUSED2)) ||
           adf_sector_bytes_non_zero(
               sector_data, offsetof(ADF_FileHeaderLayout, UNUSED3),
               sizeof(((ADF_FileHeaderLayout*)0)->UNUSED3)) ||
           adf_sector_bytes_non_zero(
               sector_data, offsetof(ADF_FileHeaderLayout, UNUSED4),
               sizeof(((ADF_FileHeaderLayout*)0)->UNUSED4)) ||
           adf_read_be32(sector_data +
                         offsetof(ADF_FileHeaderLayout, real_entry)) != 0u ||
           adf_sector_bytes_non_zero(
               sector_data, offsetof(ADF_FileHeaderLayout, UNUSED5),
               sizeof(((ADF_FileHeaderLayout*)0)->UNUSED5));
}

static int adf_filelist_unused_not_zero(const uint8_t* sector_data) {
    if (!sector_data)
        return 0;

    return adf_sector_bytes_non_zero(
               sector_data, offsetof(ADF_FileExtensionLayout, UNUSED1),
               sizeof(((ADF_FileExtensionLayout*)0)->UNUSED1)) ||
           adf_sector_bytes_non_zero(
               sector_data, offsetof(ADF_FileExtensionLayout, UNUSED2),
               sizeof(((ADF_FileExtensionLayout*)0)->UNUSED2)) ||
           adf_sector_bytes_non_zero(
               sector_data, offsetof(ADF_FileExtensionLayout, info),
               sizeof(((ADF_FileExtensionLayout*)0)->info)) ||
           adf_sector_bytes_non_zero(
               sector_data, offsetof(ADF_FileExtensionLayout, UNUSED3),
               sizeof(((ADF_FileExtensionLayout*)0)->UNUSED3));
}

static int adf_is_sector_num_valid(const ADF_File* adf, uint32_t sector,
                                   uint32_t min_sector) {
    if (!adf)
        return 0;
    return sector >= min_sector && sector < adf->num_sectors;
}

static uint8_t* adf_sector_ptr(const ADF_File* adf, uint32_t sector) {
    if (!adf_is_sector_num_valid(adf, sector, 0u))
        return NULL;
    return adf->data + ((size_t)sector * ADF_SECTOR_SIZE_INTERNAL);
}

static int adf_is_sector_type_data(const uint8_t* sector_data) {
    return adf_read_be32(sector_data + ADF_OFF_BLOCK_TYPE) == ADF_T_DATA;
}

static int adf_is_sector_type_header(const uint8_t* sector_data) {
    return adf_read_be32(sector_data + ADF_OFF_BLOCK_TYPE) == ADF_T_HEADER;
}

static int adf_is_sector_type_list(const uint8_t* sector_data) {
    return adf_read_be32(sector_data + ADF_OFF_BLOCK_TYPE) == ADF_T_LIST;
}

static int adf_is_sector_secondary_type_rootblock(const uint8_t* sector_data) {
    return adf_read_be32(sector_data + ADF_OFF_BLOCK_SECONDARY_TYPE) ==
           ADF_ST_ROOT;
}

static int adf_is_sector_secondary_type_dir_header(const uint8_t* sector_data) {
    return adf_read_be32(sector_data + ADF_OFF_BLOCK_SECONDARY_TYPE) ==
           ADF_ST_DIR;
}

static int
adf_is_sector_secondary_type_file_header(const uint8_t* sector_data) {
    return adf_read_be32(sector_data + ADF_OFF_BLOCK_SECONDARY_TYPE) ==
           ADF_ST_FILE;
}

static int
adf_is_sector_secondary_type_file_extension(const uint8_t* sector_data) {
    return adf_is_sector_secondary_type_file_header(sector_data);
}

static int adf_categorize_sector(const ADF_File* adf, uint32_t sector_num) {
    uint8_t* sector_data;

    if (!adf_is_sector_num_valid(adf, sector_num, 0u))
        return ADF_SECTOR_UNRECOGNIZED;
    if (sector_num == 0u || sector_num == 1u)
        return ADF_SECTOR_IS_BOOTBLOCK;

    sector_data = adf_sector_ptr(adf, sector_num);
    if (!sector_data)
        return ADF_SECTOR_UNRECOGNIZED;

    if (adf_is_sector_type_data(sector_data) && !adf->is_ffs) {
        return ADF_SECTOR_IS_OFS_DATA;
    }
    if (adf_is_sector_type_header(sector_data)) {
        if (adf_is_sector_secondary_type_rootblock(sector_data))
            return ADF_SECTOR_IS_ROOTBLOCK;
        if (adf_is_sector_secondary_type_dir_header(sector_data))
            return ADF_SECTOR_IS_DIR_HEADER;
        if (adf_is_sector_secondary_type_file_header(sector_data))
            return ADF_SECTOR_IS_FILE_HEADER;
    }
    if (adf_is_sector_type_list(sector_data) &&
        adf_is_sector_secondary_type_file_extension(sector_data)) {
        return ADF_SECTOR_IS_FILE_EXTENSION_BLOCK;
    }
    return ADF_SECTOR_UNRECOGNIZED;
}

static int adf_get_rootblock_sector(const ADF_File* adf) {
    uint8_t* bootblock;
    uint32_t from_boot;
    uint32_t fallback;

    if (!adf)
        return -1;
    bootblock = adf_sector_ptr(adf, 0u);
    if (!bootblock)
        return -1;

    from_boot = adf_read_be32(bootblock + ADF_OFF_BOOTBLOCK_ROOTBLOCK_PTR);
    if (adf_is_sector_num_valid(adf, from_boot, 2u) &&
        adf_categorize_sector(adf, from_boot) == ADF_SECTOR_IS_ROOTBLOCK) {
        return (int)from_boot;
    }

    fallback = adf->num_sectors >= ADF_NUM_SECTORS_HD ? ADF_ROOTBLOCK_SECTOR_HD
                                                      : ADF_ROOTBLOCK_SECTOR_DD;
    if (adf_is_sector_num_valid(adf, fallback, 2u) &&
        adf_categorize_sector(adf, fallback) == ADF_SECTOR_IS_ROOTBLOCK) {
        return (int)fallback;
    }

    return -1;
}

static int adf_init_from_buffer(ADF_File* adf, const unsigned char* adf_buf,
                                size_t adf_size) {
    uint8_t dos_flags;
    if (!adf || !adf_buf)
        return 0;
    if (adf_size < ADF_BOOTBLOCK_SIZE_BYTES)
        return 0;
    // if((adf_size % ADF_SECTOR_SIZE_INTERNAL) != 0u) return 0;

    memset(adf, 0, sizeof(*adf));
    adf->data = (uint8_t*)adf_buf;
    adf->filesize = adf_size;
    adf->num_sectors = adf_size / ADF_SECTOR_SIZE_INTERNAL;

    if (adf->data[0] == 'D' && adf->data[1] == 'O' && adf->data[2] == 'S') {
        dos_flags = adf->data[3];
        adf->is_ffs = (dos_flags & 0x01u) != 0u;
        adf->is_intl = (dos_flags & 0x02u) != 0u;
    } else {
        adf->is_ffs = 0;
        adf->is_intl = 0;
    }

    adf->rootblock_sector = adf_get_rootblock_sector(adf);
    return adf->rootblock_sector != -1;
}

static void DynamicArray_init(DynamicArray* arr) {
    arr->array = NULL;
    arr->size = 0;
    arr->capacity = 0;
}

static void DynamicArray_free(DynamicArray* arr) {
    free(arr->array);
    arr->array = NULL;
    arr->size = 0;
    arr->capacity = 0;
}

static void BlockReferenceList_init(BlockReferenceList* refs) {
    if (!refs)
        return;
    refs->items = NULL;
    refs->size = 0u;
    refs->capacity = 0u;
}

static void BlockReferenceList_free(BlockReferenceList* refs) {
    size_t i;

    if (!refs)
        return;
    for (i = 0u; i < refs->size; i++) {
        DynamicArray_free(&refs->items[i].owners);
    }
    free(refs->items);
    refs->items = NULL;
    refs->size = 0u;
    refs->capacity = 0u;
}

static BlockReferenceEntry*
BlockReferenceList_get_or_add(BlockReferenceList* refs,
                              uint32_t            target_sector) {
    size_t               i;
    BlockReferenceEntry* next;
    size_t               next_capacity;

    if (!refs || target_sector == 0u)
        return NULL;

    for (i = 0u; i < refs->size; i++) {
        if (refs->items[i].target_sector == target_sector)
            return &refs->items[i];
    }

    if (refs->size == refs->capacity) {
        next_capacity = refs->capacity == 0u ? 16u : refs->capacity * 2u;
        next = (BlockReferenceEntry*)realloc(
            refs->items, next_capacity * sizeof(BlockReferenceEntry));
        if (!next)
            return NULL;
        refs->items = next;
        refs->capacity = next_capacity;
    }

    refs->items[refs->size].target_sector = target_sector;
    DynamicArray_init(&refs->items[refs->size].owners);
    refs->size++;
    return &refs->items[refs->size - 1u];
}

static void adf_parse_issue_list_init(ADF_ParseIssueList* issues) {
    if (!issues)
        return;
    issues->items = NULL;
    issues->size = 0;
    issues->capacity = 0;
}

static void adf_parse_issue_list_free(ADF_ParseIssueList* issues) {
    if (!issues)
        return;
    free(issues->items);
    issues->items = NULL;
    issues->size = 0;
    issues->capacity = 0;
}

static int adf_parse_issue_list_add(ADF_ParseIssueList* issues,
                                    ADF_ParseIssueCode code, uint32_t sector,
                                    uint32_t related_sector, uint32_t value) {
    ADF_ParseIssue* next;
    size_t          next_capacity;

    if (!issues)
        return 0;
    if (issues->size == issues->capacity) {
        next_capacity = issues->capacity == 0u ? 16u : issues->capacity * 2u;
        next = (ADF_ParseIssue*)realloc(issues->items,
                                        next_capacity * sizeof(ADF_ParseIssue));
        if (!next)
            return 0;
        issues->items = next;
        issues->capacity = next_capacity;
    }

    issues->items[issues->size].code = code;
    issues->items[issues->size].sector = sector;
    issues->items[issues->size].related_sector = related_sector;
    issues->items[issues->size].value = value;
    issues->size++;
    return 1;
}

static int DynamicArray_find(DynamicArray* arr, uint32_t element) {
    size_t index;
    for (index = 0; index < arr->size; index++) {
        if (arr->array[index] == element)
            return (int)index;
    }
    return -1;
}

static int DynamicArray_add_distinct(DynamicArray* arr, uint32_t element) {
    uint32_t* next;
    size_t    next_capacity;

    if (DynamicArray_find(arr, element) != -1)
        return 0;

    if (arr->size == arr->capacity) {
        next_capacity = arr->capacity == 0u ? 16u : arr->capacity * 2u;
        next = (uint32_t*)realloc(arr->array, next_capacity * sizeof(uint32_t));
        if (!next)
            return 0;
        arr->array = next;
        arr->capacity = next_capacity;
    }

    arr->array[arr->size++] = element;
    return 1;
}

static int adf_is_block_checksum_valid(const uint8_t* sector_data) {
    uint32_t sum = 0u;
    size_t   index;

    if (!sector_data)
        return 0;
    for (index = 0u; index < (ADF_SECTOR_SIZE_INTERNAL / 4u); index++) {
        sum += adf_read_be32(sector_data + (index * 4u));
    }
    return sum == 0u;
}

static void adf_track_block_reference(BlockReferenceList* references,
                                      ADF_ParseIssueList* issues,
                                      uint32_t            owner_sector,
                                      uint32_t            target_sector) {
    BlockReferenceEntry* entry;
    (void)issues;

    if (!references || target_sector == 0u)
        return;
    entry = BlockReferenceList_get_or_add(references, target_sector);
    if (!entry)
        return;
    DynamicArray_add_distinct(&entry->owners, owner_sector);
}

static void adf_emit_referred_twice_issues(const BlockReferenceList* references,
                                           ADF_ParseIssueList*       issues) {
    size_t i;
    size_t j;

    if (!references || !issues)
        return;

    for (i = 0u; i < references->size; i++) {
        const BlockReferenceEntry* entry = &references->items[i];
        if (entry->owners.size <= 1u)
            continue;

        adf_parse_issue_list_add(issues, ADF_PARSE_ISSUE_BLOCK_REFERRED_TWICE,
                                 entry->target_sector, entry->target_sector,
                                 (uint32_t)entry->owners.size);

        for (j = 0u; j < entry->owners.size; j++) {
            adf_parse_issue_list_add(issues,
                                     ADF_PARSE_ISSUE_BLOCK_REFERRED_TWICE_ALL_REFS,
                                     entry->owners.array[j], entry->target_sector,
                                     (uint32_t)entry->owners.size);
        }
    }
}

static void adf_validate_common_block_issues(const ADF_File*     adf,
                                             uint32_t            sector,
                                             ADF_ParseIssueList* issues) {
    uint8_t* sector_data;
    uint32_t block_type;
    uint32_t sec_type;

    if (!adf || !adf_is_sector_num_valid(adf, sector, 2u))
        return;

    sector_data = adf_sector_ptr(adf, sector);
    if (!sector_data)
        return;

    block_type = adf_read_be32(sector_data + ADF_OFF_BLOCK_TYPE);
    sec_type = adf_read_be32(sector_data + ADF_OFF_BLOCK_SECONDARY_TYPE);

    if (!(adf->is_ffs && block_type == ADF_T_DATA) &&
        !adf_is_block_checksum_valid(sector_data)) {
        adf_parse_issue_list_add(issues, ADF_PARSE_ISSUE_WRONG_CHECKSUM, sector,
                                 sector, block_type);
    }

    if ((block_type == ADF_T_HEADER || block_type == ADF_T_LIST) &&
        sec_type != ADF_ST_ROOT && sec_type != ADF_ST_DIR &&
        sec_type != ADF_ST_FILE) {
        adf_parse_issue_list_add(issues, ADF_PARSE_ISSUE_UNKNOWN_SECTYPE, sector,
                                 sector, sec_type);
    }
}

static void DirectoryEntries_init(DirectoryEntries* arr) {
    arr->array = NULL;
    arr->size = 0;
    arr->capacity = 0;
}

static void DirectoryEntries_free(DirectoryEntries* arr) {
    free(arr->array);
    arr->array = NULL;
    arr->size = 0;
    arr->capacity = 0;
}

static int DirectoryEntries_find_by_header(const DirectoryEntries* arr,
                                           uint32_t                header_key) {
    size_t index;
    for (index = 0; index < arr->size; index++) {
        if (arr->array[index].header_key == header_key)
            return (int)index;
    }
    return -1;
}

static int DirectoryEntries_add_or_update(DirectoryEntries*     arr,
                                          const DirectoryEntry* element) {
    DirectoryEntry* next;
    size_t          next_capacity;
    int             existing;

    existing = DirectoryEntries_find_by_header(arr, element->header_key);
    if (existing >= 0) {
        arr->array[existing] = *element;
        return 1;
    }

    if (arr->size == arr->capacity) {
        next_capacity = arr->capacity == 0u ? 32u : arr->capacity * 2u;
        next = (DirectoryEntry*)realloc(arr->array,
                                        next_capacity * sizeof(DirectoryEntry));
        if (!next)
            return 0;
        arr->array = next;
        arr->capacity = next_capacity;
    }

    arr->array[arr->size++] = *element;
    return 1;
}

static void adf_read_name(const uint8_t* sector_data, size_t length_offset,
                          size_t text_offset, size_t max_name_length,
                          char* out_name, size_t out_name_size) {
    size_t copy_len;
    if (!out_name || out_name_size == 0u)
        return;
    out_name[0] = 0;

    copy_len = sector_data[length_offset];
    if (copy_len > max_name_length)
        copy_len = max_name_length;
    if (copy_len >= out_name_size)
        copy_len = out_name_size - 1u;

    if (copy_len > 0u) {
        memcpy(out_name, sector_data + text_offset, copy_len);
    }
    out_name[copy_len] = 0;
}

static int adf_read_entry_name_for_hash(const ADF_File* adf,
                                        uint32_t entry_sector, char* out_name,
                                        size_t out_name_size) {
    uint8_t* sector_data;
    int      sector_type;

    if (!adf || !out_name || out_name_size == 0u)
        return 0;
    out_name[0] = 0;
    if (!adf_is_sector_num_valid(adf, entry_sector, 2u))
        return 0;

    sector_data = adf_sector_ptr(adf, entry_sector);
    if (!sector_data)
        return 0;

    sector_type = adf_categorize_sector(adf, entry_sector);
    if (sector_type != ADF_SECTOR_IS_DIR_HEADER &&
        sector_type != ADF_SECTOR_IS_FILE_HEADER) {
        return 0;
    }

    adf_read_name(sector_data, ADF_OFF_ENTRY_NAME_LEN, ADF_OFF_ENTRY_NAME,
                  ADF_MAX_NAME_LENGTH, out_name, out_name_size);
    return out_name[0] != 0;
}

static void adf_validate_hashtable_hash_chain(const ADF_File*     adf,
                                              uint32_t            container_sector,
                                              uint32_t            first_sector,
                                              uint8_t             expected_bucket,
                                              ADF_ParseIssueList* issues) {
    DynamicArray visited_chain;
    uint32_t     current_sector = first_sector;
    unsigned     guard = 0u;

    if (!adf || first_sector == 0u)
        return;

    DynamicArray_init(&visited_chain);
    while (current_sector != 0u && guard++ < adf->num_sectors) {
        uint8_t* sector_data;
        char     entry_name[ADF_MAX_NAME_LENGTH + 1u];
        uint8_t  actual_bucket;
        uint32_t next_hash_chain;

        if (!adf_is_sector_num_valid(adf, current_sector, 2u))
            break;
        if (!DynamicArray_add_distinct(&visited_chain, current_sector))
            break;

        if (!adf_read_entry_name_for_hash(adf, current_sector, entry_name,
                                          sizeof(entry_name)))
            break;
        actual_bucket = adf_hash_name_local(entry_name, adf->is_intl);
        if (actual_bucket != expected_bucket) {
            adf_parse_issue_list_add(
                issues, ADF_PARSE_ISSUE_HASHTABLE_WRONG_HASH_VALUE, container_sector,
                current_sector,
                adf_pack_expected_actual_hash(expected_bucket, actual_bucket));
        }

        sector_data = adf_sector_ptr(adf, current_sector);
        if (!sector_data)
            break;
        next_hash_chain = adf_read_be32(sector_data + ADF_OFF_ENTRY_HASH_CHAIN);
        if (next_hash_chain == current_sector)
            break;
        current_sector = next_hash_chain;
    }

    DynamicArray_free(&visited_chain);
}

static void adf_build_entry_path(const DirectoryEntries* entries,
                                 int entry_index, uint32_t rootblock_sector,
                                 char* out_path, size_t out_path_size,
                                 unsigned depth) {
    const DirectoryEntry* entry;
    int                   parent_index;
    char                  parent_path[ADF_MAX_PATH_LENGTH + 1u];

    if (!out_path || out_path_size == 0u || !entries || entry_index < 0 ||
        (size_t)entry_index >= entries->size) {
        return;
    }
    out_path[0] = 0;

    entry = &entries->array[entry_index];
    if (depth > 64u) {
        snprintf(out_path, out_path_size, "%s", entry->name);
        return;
    }

    if (entry->parent == 0u || entry->parent == rootblock_sector) {
        snprintf(out_path, out_path_size, "%s", entry->name);
        return;
    }

    parent_index = DirectoryEntries_find_by_header(entries, entry->parent);
    if (parent_index < 0 || parent_index == entry_index) {
        snprintf(out_path, out_path_size, "%s", entry->name);
        return;
    }

    parent_path[0] = 0;
    adf_build_entry_path(entries, parent_index, rootblock_sector, parent_path,
                         sizeof(parent_path), depth + 1u);

    if (parent_path[0] == 0) {
        snprintf(out_path, out_path_size, "%s", entry->name);
        return;
    }

    snprintf(out_path, out_path_size, "%s/%s", parent_path, entry->name);
}

static void adf_finalize_entry_paths(const ADF_File*   adf,
                                     DirectoryEntries* entries) {
    size_t index;
    for (index = 0; index < entries->size; index++) {
        adf_build_entry_path(entries, (int)index, (uint32_t)adf->rootblock_sector,
                             entries->array[index].path,
                             sizeof(entries->array[index].path), 0u);
    }
}

static void adf_collect_entries_from_sector(
    const ADF_File* adf, uint32_t sector, DirectoryEntries* entries,
    DynamicArray* visited, BlockReferenceList* references,
    ADF_ParseIssueList* issues, uint32_t expected_parent) {
    uint8_t*       sector_data;
    int            sector_type;
    uint32_t       hash;
    uint32_t       next_hash_chain;
    size_t         hash_index;
    DirectoryEntry entry;

    if (!adf_is_sector_num_valid(adf, sector, 2u)) {
        adf_parse_issue_list_add(issues, ADF_PARSE_ISSUE_BLOCK_OUT_OF_BOUNDS,
                                 expected_parent, sector, sector);
        return;
    }
    if (!DynamicArray_add_distinct(visited, sector))
        return;

    sector_data = adf_sector_ptr(adf, sector);
    if (!sector_data)
        return;

    adf_validate_common_block_issues(adf, sector, issues);
    sector_type = adf_categorize_sector(adf, sector);

    if (sector_type == ADF_SECTOR_IS_ROOTBLOCK ||
        sector_type == ADF_SECTOR_IS_DIR_HEADER) {
        if (sector_type == ADF_SECTOR_IS_ROOTBLOCK) {
            if (adf_read_be32(sector_data + ADF_OFF_BLOCK_TYPE) != ADF_T_HEADER) {
                adf_parse_issue_list_add(
                    issues, ADF_PARSE_ISSUE_ROOT_TYPE_NOT_T_SHORT, sector, sector,
                    adf_read_be32(sector_data + ADF_OFF_BLOCK_TYPE));
            }
            if (adf_read_be32(sector_data + ADF_OFF_ROOT_HT_SIZE) !=
                ADF_HASH_TABLE_SIZE) {
                adf_parse_issue_list_add(
                    issues, ADF_PARSE_ISSUE_ROOT_WRONG_HTSIZE, sector, sector,
                    adf_read_be32(sector_data + ADF_OFF_ROOT_HT_SIZE));
            }
            if (sector_data[ADF_OFF_ROOT_NAME_LEN] > ADF_MAX_NAME_LENGTH) {
                adf_parse_issue_list_add(issues, ADF_PARSE_ISSUE_ROOT_NAME_TOO_LONG,
                                         sector, sector,
                                         sector_data[ADF_OFF_ROOT_NAME_LEN]);
            }
            if (adf_root_unused_not_zero(sector_data)) {
                adf_parse_issue_list_add(issues, ADF_PARSE_ISSUE_ROOT_UNUSED_NOT_ZERO,
                                         sector, sector, 0u);
            }
        }

        if (sector_type == ADF_SECTOR_IS_DIR_HEADER) {
            if (adf_read_be32(sector_data + ADF_OFF_BLOCK_TYPE) != ADF_T_HEADER) {
                adf_parse_issue_list_add(
                    issues, ADF_PARSE_ISSUE_USERDIR_TYPE_NOT_T_SHORT, sector, sector,
                    adf_read_be32(sector_data + ADF_OFF_BLOCK_TYPE));
            }
            if (adf_read_be32(sector_data + ADF_OFF_ENTRY_OWNKEY) != sector) {
                adf_parse_issue_list_add(
                    issues, ADF_PARSE_ISSUE_USERDIR_WRONG_OWNKEY, sector, sector,
                    adf_read_be32(sector_data + ADF_OFF_ENTRY_OWNKEY));
            }
            if (expected_parent != 0u &&
                adf_read_be32(sector_data + ADF_OFF_ENTRY_PARENT) !=
                    expected_parent) {
                adf_parse_issue_list_add(
                    issues, ADF_PARSE_ISSUE_USERDIR_WRONG_PARENT, sector,
                    expected_parent, adf_read_be32(sector_data + ADF_OFF_ENTRY_PARENT));
            }
            if (sector_data[ADF_OFF_ENTRY_NAME_LEN] > ADF_MAX_NAME_LENGTH) {
                adf_parse_issue_list_add(issues, ADF_PARSE_ISSUE_USERDIR_NAME_TOO_LONG,
                                         sector, sector,
                                         sector_data[ADF_OFF_ENTRY_NAME_LEN]);
            }
            if (sector_data[ADF_OFF_ENTRY_COMMENT_LEN] > ADF_MAX_COMMENT_LENGTH) {
                adf_parse_issue_list_add(
                    issues, ADF_PARSE_ISSUE_USERDIR_COMMENT_TOO_LONG, sector, sector,
                    sector_data[ADF_OFF_ENTRY_COMMENT_LEN]);
            }
            if (!adf->is_ffs &&
                adf_read_be32(sector_data + ADF_OFF_ENTRY_EXTENSION) != 0u) {
                adf_parse_issue_list_add(
                    issues, ADF_PARSE_ISSUE_USERDIR_EXTENSION_NOT_ZERO, sector, sector,
                    adf_read_be32(sector_data + ADF_OFF_ENTRY_EXTENSION));
            }
            if (adf_userdir_unused_not_zero(sector_data)) {
                adf_parse_issue_list_add(issues,
                                         ADF_PARSE_ISSUE_USERDIR_UNUSED_NOT_ZERO,
                                         sector, sector, 0u);
            }

            memset(&entry, 0, sizeof(entry));
            entry.sector = sector;
            entry.header_key = adf_read_be32(sector_data + ADF_OFF_BLOCK_HEADER_KEY);
            if (entry.header_key == 0u)
                entry.header_key = sector;
            entry.parent = adf_read_be32(sector_data + ADF_OFF_ENTRY_PARENT);
            entry.byte_size = 0u;
            entry.is_dir = 1;
            adf_read_name(sector_data, ADF_OFF_ENTRY_NAME_LEN, ADF_OFF_ENTRY_NAME,
                          ADF_MAX_NAME_LENGTH, entry.name, sizeof(entry.name));
            if (entry.name[0] == 0)
                snprintf(entry.name, sizeof(entry.name), "dir-%u", sector);
            DirectoryEntries_add_or_update(entries, &entry);
        }

        for (hash_index = 0; hash_index < ADF_HASH_TABLE_SIZE; hash_index++) {
            hash = adf_read_be32(sector_data + ADF_OFF_BLOCK_HASH_TABLE +
                                 (hash_index * ADF_HASH_ENTRY_SIZE));
            if (hash == sector) {
                adf_parse_issue_list_add(issues,
                                         sector_type == ADF_SECTOR_IS_ROOTBLOCK
                                             ? ADF_PARSE_ISSUE_ROOT_HASHTABLE_LOOP
                                             : ADF_PARSE_ISSUE_USERDIR_HASHTABLE_LOOP,
                                         sector, sector, hash);
            }
            if (hash != 0u) {
                adf_validate_hashtable_hash_chain(adf, sector, hash,
                                                  (uint8_t)hash_index, issues);
                adf_track_block_reference(references, issues, sector, hash);
            }
            if (hash != 0u && adf_is_sector_num_valid(adf, hash, 2u)) {
                adf_collect_entries_from_sector(adf, hash, entries, visited, references,
                                                issues, sector);
            } else if (hash != 0u) {
                adf_parse_issue_list_add(issues, ADF_PARSE_ISSUE_BLOCK_OUT_OF_BOUNDS,
                                         sector, hash, hash);
            }
        }

        if (sector_type == ADF_SECTOR_IS_DIR_HEADER) {
            next_hash_chain = adf_read_be32(sector_data + ADF_OFF_ENTRY_HASH_CHAIN);
            if (next_hash_chain == sector) {
                adf_parse_issue_list_add(issues, ADF_PARSE_ISSUE_USERDIR_HASHCHAIN_LOOP,
                                         sector, sector, next_hash_chain);
            }
            if (next_hash_chain != 0u && next_hash_chain != sector) {
                adf_track_block_reference(references, issues, sector, next_hash_chain);
                adf_collect_entries_from_sector(adf, next_hash_chain, entries, visited,
                                                references, issues, expected_parent);
            }
        }
        return;
    }

    if (sector_type == ADF_SECTOR_IS_FILE_HEADER) {
        if (adf_read_be32(sector_data + ADF_OFF_BLOCK_TYPE) != ADF_T_HEADER) {
            adf_parse_issue_list_add(
                issues, ADF_PARSE_ISSUE_FILEHEADER_TYPE_NOT_T_SHORT, sector, sector,
                adf_read_be32(sector_data + ADF_OFF_BLOCK_TYPE));
        }
        if (adf_read_be32(sector_data + ADF_OFF_ENTRY_OWNKEY) != sector) {
            adf_parse_issue_list_add(
                issues, ADF_PARSE_ISSUE_FILEHEADER_WRONG_OWNKEY, sector, sector,
                adf_read_be32(sector_data + ADF_OFF_ENTRY_OWNKEY));
        }
        if (expected_parent != 0u &&
            adf_read_be32(sector_data + ADF_OFF_ENTRY_PARENT) != expected_parent) {
            adf_parse_issue_list_add(
                issues, ADF_PARSE_ISSUE_FILEHEADER_WRONG_PARENT, sector,
                expected_parent, adf_read_be32(sector_data + ADF_OFF_ENTRY_PARENT));
        }
        if (sector_data[ADF_OFF_ENTRY_NAME_LEN] > ADF_MAX_NAME_LENGTH) {
            adf_parse_issue_list_add(issues, ADF_PARSE_ISSUE_FILEHEADER_NAME_TOO_LONG,
                                     sector, sector,
                                     sector_data[ADF_OFF_ENTRY_NAME_LEN]);
        }
        if (sector_data[ADF_OFF_ENTRY_COMMENT_LEN] > ADF_MAX_COMMENT_LENGTH) {
            adf_parse_issue_list_add(
                issues, ADF_PARSE_ISSUE_FILEHEADER_COMMENT_TOO_LONG, sector, sector,
                sector_data[ADF_OFF_ENTRY_COMMENT_LEN]);
        }
        if (adf_fileheader_unused_not_zero(sector_data)) {
            adf_parse_issue_list_add(issues,
                                     ADF_PARSE_ISSUE_FILEHEADER_UNUSED_NOT_ZERO,
                                     sector, sector, 0u);
        }

        memset(&entry, 0, sizeof(entry));
        entry.sector = sector;
        entry.header_key = adf_read_be32(sector_data + ADF_OFF_BLOCK_HEADER_KEY);
        if (entry.header_key == 0u)
            entry.header_key = sector;
        entry.parent = adf_read_be32(sector_data + ADF_OFF_ENTRY_PARENT);
        entry.byte_size = adf_read_be32(sector_data + ADF_OFF_ENTRY_BYTE_SIZE);
        entry.is_dir = 0;
        adf_read_name(sector_data, ADF_OFF_ENTRY_NAME_LEN, ADF_OFF_ENTRY_NAME,
                      ADF_MAX_NAME_LENGTH, entry.name, sizeof(entry.name));
        if (entry.name[0] == 0)
            snprintf(entry.name, sizeof(entry.name), "file-%u", sector);
        DirectoryEntries_add_or_update(entries, &entry);

        next_hash_chain = adf_read_be32(sector_data + ADF_OFF_ENTRY_HASH_CHAIN);
        if (next_hash_chain == sector) {
            adf_parse_issue_list_add(issues,
                                     ADF_PARSE_ISSUE_FILEHEADER_HASHCHAIN_LOOP,
                                     sector, sector, next_hash_chain);
        }
        if (next_hash_chain != 0u && next_hash_chain != sector) {
            adf_track_block_reference(references, issues, sector, next_hash_chain);
            adf_collect_entries_from_sector(adf, next_hash_chain, entries, visited,
                                            references, issues, expected_parent);
        }
    }
}

static int adf_get_dir_light(const ADF_File* adf, char* search_filename_pattern,
                             DirectoryEntries* entries, DirFlags* dir_flags,
                             ADF_ParseIssueList* issues) {
    DynamicArray       visited;
    BlockReferenceList references;

    (void)search_filename_pattern;
    (void)dir_flags;

    if (!adf || !entries || adf->rootblock_sector < 0)
        return 0;

    DynamicArray_init(&visited);
    BlockReferenceList_init(&references);
    adf_collect_entries_from_sector(adf, (uint32_t)adf->rootblock_sector, entries,
                                    &visited, &references, issues, 0u);
    adf_emit_referred_twice_issues(&references, issues);
    DynamicArray_free(&visited);
    BlockReferenceList_free(&references);
    adf_finalize_entry_paths(adf, entries);
    return (int)entries->size;
}

static int adf_get_data_blocks_from_header_dt(
    const ADF_File* adf, uint32_t header_sector, DynamicArray* data_blocks,
    uint32_t* data_size, ADF_ParseIssueList* issues, int* out_hashtable_error) {
    uint8_t* header;
    int      index;
    uint32_t extension_sector;
    uint32_t first_data_sector;
    uint32_t first_block_from_table = 0u;
    unsigned guard = 0u;
    int      hashtable_error = 0;

    if (!adf || !data_blocks || !data_size)
        return ADF_FN_FAIL;
    if (out_hashtable_error)
        *out_hashtable_error = 0;
    if (adf_categorize_sector(adf, header_sector) != ADF_SECTOR_IS_FILE_HEADER)
        return ADF_FN_FAIL;

    header = adf_sector_ptr(adf, header_sector);
    if (!header)
        return ADF_FN_FAIL;

    for (index = (int)ADF_HASH_TABLE_SIZE - 1; index >= 0; index--) {
        uint32_t sector = adf_read_be32(header + ADF_OFF_BLOCK_HASH_TABLE +
                                        ((size_t)index * ADF_HASH_ENTRY_SIZE));
        if (sector != 0u) {
            if (first_block_from_table == 0u)
                first_block_from_table = sector;
            if (adf_is_sector_num_valid(adf, sector, 2u)) {
                DynamicArray_add_distinct(data_blocks, sector);
            } else {
                hashtable_error = 1;
                adf_parse_issue_list_add(
                    issues, ADF_PARSE_ISSUE_INVALID_FILE_HEADER_HASH_SECTOR,
                    header_sector, header_sector, sector);
                break;
            }
        } else {
            break;
        }
    }

    first_data_sector = adf_read_be32(header + ADF_OFF_ENTRY_FIRST_DATA);
    if (first_data_sector != 0u && first_block_from_table != 0u &&
        first_data_sector != first_block_from_table) {
        adf_parse_issue_list_add(issues, ADF_PARSE_ISSUE_FILEHEADER_WRONG_FIRSTDATA,
                                 header_sector, first_data_sector,
                                 first_block_from_table);
    }

    *data_size = adf_read_be32(header + ADF_OFF_ENTRY_BYTE_SIZE);
    extension_sector = adf_read_be32(header + ADF_OFF_ENTRY_EXTENSION);

    while (extension_sector != 0u && guard++ < 256u &&
           adf_is_sector_num_valid(adf, extension_sector, 2u)) {
        uint8_t* ext = adf_sector_ptr(adf, extension_sector);
        uint32_t next_extension;

        if (!ext)
            break;
        if (adf_read_be32(ext + ADF_OFF_BLOCK_TYPE) != ADF_T_LIST) {
            adf_parse_issue_list_add(issues, ADF_PARSE_ISSUE_FILELIST_TYPE_NOT_T_LIST,
                                     extension_sector, extension_sector,
                                     adf_read_be32(ext + ADF_OFF_BLOCK_TYPE));
        }
        if (adf_read_be32(ext + ADF_OFF_BLOCK_SECONDARY_TYPE) != ADF_ST_FILE) {
            adf_parse_issue_list_add(
                issues, ADF_PARSE_ISSUE_FILELIST_SECTYPE_NOT_ST_FILE,
                extension_sector, extension_sector,
                adf_read_be32(ext + ADF_OFF_BLOCK_SECONDARY_TYPE));
        }
        if (adf_read_be32(ext + ADF_OFF_BLOCK_HEADER_KEY) != extension_sector) {
            adf_parse_issue_list_add(issues, ADF_PARSE_ISSUE_FILELIST_WRONG_OWNKEY,
                                     extension_sector, extension_sector,
                                     adf_read_be32(ext + ADF_OFF_BLOCK_HEADER_KEY));
        }
        if (adf_read_be32(ext + ADF_OFF_ENTRY_PARENT) != header_sector) {
            adf_parse_issue_list_add(issues, ADF_PARSE_ISSUE_FILELIST_WRONG_PARENT,
                                     extension_sector, header_sector,
                                     adf_read_be32(ext + ADF_OFF_ENTRY_PARENT));
        }
        if (adf_filelist_unused_not_zero(ext)) {
            adf_parse_issue_list_add(issues, ADF_PARSE_ISSUE_FILELIST_UNUSED_NOT_ZERO,
                                     extension_sector, extension_sector, 0u);
        }
        if (adf_categorize_sector(adf, extension_sector) !=
            ADF_SECTOR_IS_FILE_EXTENSION_BLOCK) {
            hashtable_error = 1;
            adf_parse_issue_list_add(
                issues, ADF_PARSE_ISSUE_INVALID_FILE_EXTENSION_SECTOR, header_sector,
                extension_sector, extension_sector);
            break;
        }

        for (index = (int)ADF_HASH_TABLE_SIZE - 1; index >= 0; index--) {
            uint32_t sector = adf_read_be32(ext + ADF_OFF_BLOCK_HASH_TABLE +
                                            ((size_t)index * ADF_HASH_ENTRY_SIZE));
            if (sector != 0u) {
                if (adf_is_sector_num_valid(adf, sector, 2u)) {
                    DynamicArray_add_distinct(data_blocks, sector);
                } else {
                    hashtable_error = 1;
                    adf_parse_issue_list_add(issues,
                                             ADF_PARSE_ISSUE_INVALID_FILE_EXT_HASH_SECTOR,
                                             header_sector, extension_sector, sector);
                    break;
                }
            }
        }

        next_extension = adf_read_be32(ext + ADF_OFF_ENTRY_EXTENSION);
        if (next_extension == extension_sector)
            break;
        extension_sector = next_extension;
    }

    if (extension_sector != 0u &&
        !adf_is_sector_num_valid(adf, extension_sector, 2u)) {
        hashtable_error = 1;
        adf_parse_issue_list_add(issues,
                                 ADF_PARSE_ISSUE_INVALID_FILE_EXTENSION_SECTOR,
                                 header_sector, extension_sector, extension_sector);
    }

    if (out_hashtable_error)
        *out_hashtable_error = hashtable_error;

    return ADF_FN_OK;
}

static int adf_get_data_blocks_from_ofs_next_data_chain_dt(
    const ADF_File* adf, uint32_t header_sector, uint32_t first_data_sector,
    DynamicArray* data_blocks, ADF_ParseIssueList* issues) {
    uint32_t next_data_sector = first_data_sector;
    unsigned guard = 0u;

    if (!adf || !data_blocks)
        return ADF_FN_FAIL;

    while (next_data_sector != 0u && guard++ < adf->num_sectors) {
        uint8_t* data_sector;
        uint32_t next_ptr;
        uint32_t header_key;

        if (!adf_is_sector_num_valid(adf, next_data_sector, 2u)) {
            adf_parse_issue_list_add(
                issues, ADF_PARSE_ISSUE_INVALID_OFS_NEXT_DATA_SECTOR, header_sector,
                next_data_sector, next_data_sector);
            break;
        }

        if (adf_categorize_sector(adf, next_data_sector) !=
            ADF_SECTOR_IS_OFS_DATA) {
            adf_parse_issue_list_add(
                issues, ADF_PARSE_ISSUE_INVALID_OFS_NEXT_DATA_SECTOR, header_sector,
                next_data_sector, next_data_sector);
            break;
        }

        if (!DynamicArray_add_distinct(data_blocks, next_data_sector)) {
            adf_parse_issue_list_add(issues, ADF_PARSE_ISSUE_OFS_DATA_BLOCK_LOOP,
                                     header_sector, next_data_sector,
                                     next_data_sector);
            break;
        }

        data_sector = adf_sector_ptr(adf, next_data_sector);
        if (!data_sector)
            break;

        header_key = adf_read_be32(data_sector + ADF_OFF_OFS_DATA_HEADER_KEY);
        if (header_key != 0u && header_key != header_sector) {
            adf_parse_issue_list_add(issues, ADF_PARSE_ISSUE_OFS_DATA_HEADER_MISMATCH,
                                     header_sector, next_data_sector, header_key);
        }

        next_ptr = adf_read_be32(data_sector + ADF_OFF_OFS_NEXT_DATA);
        if (next_ptr == next_data_sector) {
            adf_parse_issue_list_add(issues, ADF_PARSE_ISSUE_OFS_DATA_BLOCK_LOOP,
                                     header_sector, next_data_sector, next_ptr);
            break;
        }
        next_data_sector = next_ptr;
    }

    return data_blocks->size > 0u ? ADF_FN_OK : ADF_FN_FAIL;
}

static int adf_extract_data_sectors_to_buffer_dt(
    const ADF_File* adf, uint8_t* buffer, DynamicArray* sectors,
    uint32_t data_size, uint32_t file_header_sector, int fail_on_error,
    ADF_ParseIssueList* issues, size_t* bytes_extracted) {
    size_t index;
    size_t bytes_written = 0u;

    if (!adf || !buffer || !sectors || !bytes_extracted)
        return ADF_FN_FAIL;
    *bytes_extracted = 0u;

    for (index = 0; index < sectors->size && bytes_written < data_size; index++) {
        uint32_t sector = sectors->array[index];
        uint8_t* sector_data;
        size_t   remaining = (size_t)data_size - bytes_written;
        size_t   to_copy;

        if (!adf_is_sector_num_valid(adf, sector, 2u)) {
            if (fail_on_error)
                return ADF_FN_FAIL;
            continue;
        }

        sector_data = adf_sector_ptr(adf, sector);
        if (!sector_data) {
            if (fail_on_error)
                return ADF_FN_FAIL;
            continue;
        }

        if (adf->is_ffs) {
            to_copy = remaining < ADF_SECTOR_SIZE_INTERNAL ? remaining
                                                           : ADF_SECTOR_SIZE_INTERNAL;
            memcpy(buffer + bytes_written, sector_data, to_copy);
            bytes_written += to_copy;
            continue;
        }

        if (adf_categorize_sector(adf, sector) != ADF_SECTOR_IS_OFS_DATA) {
            adf_parse_issue_list_add(issues, ADF_PARSE_ISSUE_FILEDATA_TYPE_NOT_T_DATA,
                                     file_header_sector, sector,
                                     adf_read_be32(sector_data + ADF_OFF_BLOCK_TYPE));
            if (fail_on_error)
                return ADF_FN_FAIL;
            continue;
        }

        {
            uint32_t block_header_key =
                adf_read_be32(sector_data + ADF_OFF_OFS_DATA_HEADER_KEY);
            uint32_t block_seq = adf_read_be32(sector_data + ADF_OFF_OFS_DATA_SEQ);
            uint32_t block_data_size =
                adf_read_be32(sector_data + ADF_OFF_OFS_DATA_SIZE);
            uint32_t next_data = adf_read_be32(sector_data + ADF_OFF_OFS_NEXT_DATA);
            uint32_t expected_next = 0u;

            if ((index + 1u) < sectors->size)
                expected_next = sectors->array[index + 1u];

            if (block_header_key != 0u && block_header_key != file_header_sector) {
                adf_parse_issue_list_add(issues, ADF_PARSE_ISSUE_FILEDATA_WRONG_HEADER,
                                         file_header_sector, sector, block_header_key);
            }
            if (block_seq != (uint32_t)(index + 1u)) {
                adf_parse_issue_list_add(issues, ADF_PARSE_ISSUE_FILEDATA_WRONG_SEQNUM,
                                         file_header_sector, sector, block_seq);
            }
            if (block_data_size == 0u || block_data_size > ADF_OFS_DATA_SIZE) {
                adf_parse_issue_list_add(issues,
                                         ADF_PARSE_ISSUE_FILEDATA_WRONG_DATASIZE,
                                         file_header_sector, sector, block_data_size);
                block_data_size =
                    (uint32_t)(remaining < ADF_OFS_DATA_SIZE ? remaining
                                                             : ADF_OFS_DATA_SIZE);
            }
            if (next_data != expected_next) {
                adf_parse_issue_list_add(issues,
                                         ADF_PARSE_ISSUE_FILEDATA_WRONG_NEXTDATA,
                                         file_header_sector, sector, next_data);
            }
            if (expected_next == 0u && next_data != 0u) {
                adf_parse_issue_list_add(issues,
                                         ADF_PARSE_ISSUE_FILEDATA_REMAINING_NEXTDATA,
                                         file_header_sector, sector, next_data);
            }
            to_copy = block_data_size;
            if (to_copy > remaining)
                to_copy = remaining;
            memcpy(buffer + bytes_written, sector_data + ADF_OFF_OFS_DATA_PAYLOAD,
                   to_copy);
            bytes_written += to_copy;
        }
    }

    *bytes_extracted = bytes_written;
    return ADF_FN_OK;
}

static int adf_extract_file_with_buffer_dt(const ADF_File*     adf,
                                           uint32_t            file_header_sector,
                                           uint8_t**           out_buffer,
                                           uint32_t*           out_buffer_length,
                                           ADF_ParseIssueList* issues) {
    DynamicArray data_blocks;
    uint32_t     data_size = 0u;
    uint8_t*     buffer;
    size_t       bytes_extracted = 0u;
    int          status;
    int          hashtable_error = 0;

    if (!adf || !out_buffer || !out_buffer_length)
        return ADF_FN_FAIL;
    *out_buffer = NULL;
    *out_buffer_length = 0u;

    DynamicArray_init(&data_blocks);
    if (adf_get_data_blocks_from_header_dt(adf, file_header_sector, &data_blocks,
                                           &data_size, issues,
                                           &hashtable_error) != ADF_FN_OK) {
        adf_parse_issue_list_add(issues, ADF_PARSE_ISSUE_FILE_EXTRACT_FAILED,
                                 file_header_sector, file_header_sector, 1u);
        DynamicArray_free(&data_blocks);
        return ADF_FN_FAIL;
    }

    if (!adf->is_ffs && hashtable_error) {
        uint8_t* header = adf_sector_ptr(adf, file_header_sector);
        uint32_t first_data_sector = 0u;

        if (!header) {
            adf_parse_issue_list_add(issues, ADF_PARSE_ISSUE_FILE_EXTRACT_FAILED,
                                     file_header_sector, file_header_sector, 2u);
            DynamicArray_free(&data_blocks);
            return ADF_FN_FAIL;
        }

        first_data_sector = adf_read_be32(header + ADF_OFF_ENTRY_FIRST_DATA);
        if (!adf_is_sector_num_valid(adf, first_data_sector, 2u)) {
            adf_parse_issue_list_add(
                issues, ADF_PARSE_ISSUE_INVALID_OFS_FIRST_DATA_SECTOR,
                file_header_sector, file_header_sector, first_data_sector);
            DynamicArray_free(&data_blocks);
            return ADF_FN_FAIL;
        }

        DynamicArray_free(&data_blocks);
        DynamicArray_init(&data_blocks);

        if (adf_get_data_blocks_from_ofs_next_data_chain_dt(
                adf, file_header_sector, first_data_sector, &data_blocks, issues) !=
            ADF_FN_OK) {
            adf_parse_issue_list_add(issues, ADF_PARSE_ISSUE_FILE_EXTRACT_FAILED,
                                     file_header_sector, first_data_sector, 3u);
            DynamicArray_free(&data_blocks);
            return ADF_FN_FAIL;
        }

        adf_parse_issue_list_add(
            issues, ADF_PARSE_ISSUE_OFS_HASH_TO_NEXTDATA_FALLBACK,
            file_header_sector, first_data_sector, (uint32_t)data_blocks.size);
    }

    buffer = (uint8_t*)calloc(data_size ? data_size : 1u, 1u);
    if (!buffer) {
        adf_parse_issue_list_add(issues, ADF_PARSE_ISSUE_FILE_EXTRACT_FAILED,
                                 file_header_sector, file_header_sector, 4u);
        DynamicArray_free(&data_blocks);
        return ADF_FN_FAIL;
    }

    status = adf_extract_data_sectors_to_buffer_dt(adf, buffer, &data_blocks,
                                                   data_size, file_header_sector,
                                                   0, issues, &bytes_extracted);
    DynamicArray_free(&data_blocks);

    if (status != ADF_FN_OK) {
        adf_parse_issue_list_add(issues, ADF_PARSE_ISSUE_FILE_EXTRACT_FAILED,
                                 file_header_sector, file_header_sector,
                                 (uint32_t)status);
        free(buffer);
        return ADF_FN_FAIL;
    }

    if (data_size > 0u && bytes_extracted == 0u) {
        adf_parse_issue_list_add(issues, ADF_PARSE_ISSUE_FILE_EXTRACT_EMPTY_RESULT,
                                 file_header_sector, file_header_sector, data_size);
        free(buffer);
        return ADF_FN_FAIL;
    }

    if (bytes_extracted != (size_t)data_size) {
        adf_parse_issue_list_add(issues, ADF_PARSE_ISSUE_FILEHEADER_WRONG_BYTESIZE,
                                 file_header_sector, file_header_sector,
                                 (uint32_t)bytes_extracted);
    }

    *out_buffer = buffer;
    *out_buffer_length = (uint32_t)bytes_extracted;
    return ADF_FN_OK;
}

int adf_scan_files_via_internal_adf(
    const unsigned char* adf_buf, size_t adf_size,
    int (*process_cb)(const char* relative_path, const uint8_t* extracted_data,
                      size_t extracted_len, void* user_ctx),
    void* user_ctx, unsigned* out_scanned_files, unsigned* out_extract_errors,
    unsigned* out_scan_errors, double* out_list_fill_ms,
    double* out_extract_total_ms, double* out_total_ms) {
    ADF_File           adf;
    DirectoryEntries   entries;
    DirFlags           dir_flags = {0};
    double             total_t0;
    double             list_t0;
    double             extract_total_ms = 0.0;
    unsigned           scanned_files = 0u;
    unsigned           extract_errors = 0u;
    unsigned           scan_errors = 0u;
    size_t             index;
    ADF_ParseIssueList parser_issues;

    if (out_scanned_files)
        *out_scanned_files = 0u;
    if (out_extract_errors)
        *out_extract_errors = 0u;
    if (out_scan_errors)
        *out_scan_errors = 0u;
    if (out_list_fill_ms)
        *out_list_fill_ms = 0.0;
    if (out_extract_total_ms)
        *out_extract_total_ms = 0.0;
    if (out_total_ms)
        *out_total_ms = 0.0;

    if (!adf_buf || adf_size == 0u || !process_cb)
        return 0;
    if (!adf_init_from_buffer(&adf, adf_buf, adf_size))
        return 0;

    total_t0 = adf_now_ms();
    DirectoryEntries_init(&entries);
    adf_parse_issue_list_init(&parser_issues);

    list_t0 = adf_now_ms();
    adf_get_dir_light(&adf, NULL, &entries, &dir_flags, &parser_issues);
    if (out_list_fill_ms)
        *out_list_fill_ms = adf_now_ms() - list_t0;

    for (index = 0; index < entries.size; index++) {
        const DirectoryEntry* entry = &entries.array[index];
        uint8_t*              extracted_data = NULL;
        uint32_t              extracted_length = 0u;
        double                extract_t0;

        if (entry->is_dir)
            continue;
        scanned_files++;

        extract_t0 = adf_now_ms();
        if (adf_extract_file_with_buffer_dt(
                &adf, entry->header_key ? entry->header_key : entry->sector,
                &extracted_data, &extracted_length, &parser_issues) != ADF_FN_OK) {
            extract_errors++;
            continue;
        }
        extract_total_ms += adf_now_ms() - extract_t0;

        if (!process_cb(entry->path[0] ? entry->path : entry->name, extracted_data,
                        extracted_length, user_ctx)) {
            scan_errors++;
        }

        free(extracted_data);
    }

    DirectoryEntries_free(&entries);
    adf_parse_issue_list_free(&parser_issues);

    if (out_scanned_files)
        *out_scanned_files = scanned_files;
    if (out_extract_errors)
        *out_extract_errors = extract_errors;
    if (out_scan_errors)
        *out_scan_errors = scan_errors;
    if (out_extract_total_ms)
        *out_extract_total_ms = extract_total_ms;
    if (out_total_ms)
        *out_total_ms = adf_now_ms() - total_t0;
    return 1;
}

int load_adf_bootblock(const char* adf_path, void* out1k) {
    print_trace("[ADF] Opening: %s\n", adf_path);
    FILE* f = fopen(adf_path, "rb");
    if (!f) {
        fprintf(stderr, "[ADF] fopen failed: %s\n", adf_path ? adf_path : "<null>");
        return -1;
    }
    size_t n = fread(out1k, 1, ADF_BOOTBLOCK_SIZE_BYTES, f);
    fclose(f);
    print_trace("[ADF] Read %u bytes from bootblock\n", (unsigned)n);
    return (n == ADF_BOOTBLOCK_SIZE_BYTES) ? 0 : -2;
}