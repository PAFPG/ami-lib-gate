#ifndef ADF_LAYOUT_OFFSETS_H
#define ADF_LAYOUT_OFFSETS_H

#include <stddef.h>
#include <stdint.h>

typedef struct
{
    uint32_t type;
    uint32_t header_key;
    uint32_t high_seq;
    uint32_t ht_size;
    uint32_t first_data;
    uint32_t chksum;
    uint32_t ht[72];
    uint32_t bm_flag;
    uint32_t bm_pages[25];
    uint32_t bm_ext;
    uint32_t r_days;
    uint32_t r_mins;
    uint32_t r_ticks;
    uint8_t  name_len;
    char     diskname[30];
    uint8_t  UNUSED1;
    uint32_t UNUSED2;
    uint32_t UNUSED3;
    uint32_t v_days;
    uint32_t v_mins;
    uint32_t v_ticks;
    uint32_t c_days;
    uint32_t c_mins;
    uint32_t c_ticks;
    uint32_t next_hash;
    uint32_t parent_dir;
    uint32_t extension;
    uint32_t sec_type;
} ADF_RootBlockLayout;

typedef struct
{
    uint32_t type;
    uint32_t header_key;
    uint32_t UNUSED1[3];
    uint32_t chksum;
    uint32_t ht[72];
    uint32_t UNUSED2[2];
    uint32_t protect;
    uint32_t UNUSED3;
    uint8_t  comm_len;
    char     comment[80];
    char     UNUSED4[11];
    uint32_t days;
    uint32_t mins;
    uint32_t ticks;
    uint8_t  name_len;
    char     dirname[31];
    uint32_t UNUSED5[2];
    uint32_t next_link;
    uint32_t UNUSED6[5];
    uint32_t hash_chain;
    uint32_t parent;
    uint32_t extension;
    uint32_t sec_type;
} ADF_DirectoryHeaderLayout;

typedef struct
{
    uint32_t type;
    uint32_t header_key;
    uint32_t high_seq;
    uint32_t data_size;
    uint32_t first_data;
    uint32_t chksum;
    uint32_t data_blocks[72];
    uint32_t UNUSED1;
    uint16_t UID;
    uint16_t GID;
    uint32_t protect;
    uint32_t byte_size;
    uint8_t  comm_len;
    char     comment[79];
    char     UNUSED2[12];
    uint32_t days;
    uint32_t mins;
    uint32_t ticks;
    uint8_t  name_len;
    char     filename[30];
    char     UNUSED3[1];
    uint32_t UNUSED4;
    uint32_t real_entry;
    uint32_t next_link;
    uint32_t UNUSED5[5];
    uint32_t hash_chain;
    uint32_t parent;
    uint32_t extension;
    uint32_t sec_type;
} ADF_FileHeaderLayout;

typedef struct
{
    uint32_t type;
    uint32_t header_key;
    uint32_t high_seq;
    uint32_t UNUSED1;
    uint32_t UNUSED2;
    uint32_t chksum;
    uint32_t data_blocks[72];
    uint32_t info[46];
    uint32_t UNUSED3;
    uint32_t parent;
    uint32_t extension;
    uint32_t sec_type;
} ADF_FileExtensionLayout;

typedef struct
{
    uint32_t type;
    uint32_t header_key;
    uint32_t seq_num;
    uint32_t data_size;
    uint32_t next_data;
    uint32_t chksum;
    uint8_t  data[488];
} ADF_DataBlockOFSLayout;

#define ADF_OFF_BLOCK_TYPE ((size_t)offsetof(ADF_FileHeaderLayout, type))
#define ADF_OFF_BLOCK_HEADER_KEY \
    ((size_t)offsetof(ADF_FileHeaderLayout, header_key))
#define ADF_OFF_BLOCK_HASH_TABLE \
    ((size_t)offsetof(ADF_FileHeaderLayout, data_blocks))
#define ADF_OFF_BLOCK_SECONDARY_TYPE \
    ((size_t)offsetof(ADF_FileHeaderLayout, sec_type))

#define ADF_OFF_ENTRY_BYTE_SIZE \
    ((size_t)offsetof(ADF_FileHeaderLayout, byte_size))
#define ADF_OFF_ENTRY_COMMENT_LEN \
    ((size_t)offsetof(ADF_FileHeaderLayout, comm_len))
#define ADF_OFF_ENTRY_NAME_LEN \
    ((size_t)offsetof(ADF_FileHeaderLayout, name_len))
#define ADF_OFF_ENTRY_NAME ((size_t)offsetof(ADF_FileHeaderLayout, filename))
#define ADF_OFF_ENTRY_HASH_CHAIN \
    ((size_t)offsetof(ADF_FileHeaderLayout, hash_chain))
#define ADF_OFF_ENTRY_PARENT ((size_t)offsetof(ADF_FileHeaderLayout, parent))
#define ADF_OFF_ENTRY_EXTENSION \
    ((size_t)offsetof(ADF_FileHeaderLayout, extension))
#define ADF_OFF_ENTRY_FIRST_DATA \
    ((size_t)offsetof(ADF_FileHeaderLayout, first_data))
#define ADF_OFF_ENTRY_OWNKEY \
    ((size_t)offsetof(ADF_FileHeaderLayout, header_key))

#define ADF_OFF_ROOT_HT_SIZE ((size_t)offsetof(ADF_RootBlockLayout, ht_size))
#define ADF_OFF_ROOT_NAME_LEN ((size_t)offsetof(ADF_RootBlockLayout, name_len))

#define ADF_OFF_OFS_DATA_SIZE \
    ((size_t)offsetof(ADF_DataBlockOFSLayout, data_size))
#define ADF_OFF_OFS_DATA_PAYLOAD \
    ((size_t)offsetof(ADF_DataBlockOFSLayout, data))
#define ADF_OFF_OFS_DATA_HEADER_KEY \
    ((size_t)offsetof(ADF_DataBlockOFSLayout, header_key))
#define ADF_OFF_OFS_DATA_SEQ ((size_t)offsetof(ADF_DataBlockOFSLayout, seq_num))
#define ADF_OFF_OFS_NEXT_DATA \
    ((size_t)offsetof(ADF_DataBlockOFSLayout, next_data))

#endif
