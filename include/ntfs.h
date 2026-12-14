#ifndef NTFS_H
#define NTFS_H

#include "types.h"

/* NTFS 3.1 packed structures */

#define NTFS_OEM_ID                     "NTFS    "
#define NTFS_BOOT_SIGNATURE             0xAA55
#define NTFS_MFT_MAGIC                  "FILE"
#define NTFS_INDX_MAGIC                 "INDX"

/* System MFT record numbers */
#define NTFS_MFT_REC_MFT                0ULL   /* $MFT record */
#define NTFS_MFT_REC_MFTMIRR            1ULL   /* $MFTMirr record */
#define NTFS_MFT_REC_LOGFILE            2ULL   /* $LogFile record */
#define NTFS_MFT_REC_VOLUME             3ULL   /* $Volume record */
#define NTFS_MFT_REC_ATTRDEF            4ULL   /* $AttrDef record */
#define NTFS_MFT_REC_ROOT               5ULL   /* Root directory record */
#define NTFS_MFT_REC_BITMAP             6ULL   /* Cluster allocation bitmap */
#define NTFS_MFT_REC_BOOT               7ULL   /* $Boot record */
#define NTFS_MFT_REC_BADCLUS            8ULL   /* $BadClus record */
#define NTFS_MFT_REC_SECURE             9ULL   /* $Secure record */
#define NTFS_MFT_REC_UPCASE             10ULL  /* $UpCase record */
#define NTFS_MFT_REC_EXTEND             11ULL  /* $Extend record */
#define NTFS_MFT_REC_FIRST_USER         24ULL  /* First user MFT slot */

/* MFT Record Header Flags */
#define NTFS_MFT_FLAG_IN_USE            0x0001
#define NTFS_MFT_FLAG_IS_DIRECTORY      0x0002

/* NTFS Attribute Types */
#define NTFS_ATTR_STANDARD_INFORMATION  0x00000010U
#define NTFS_ATTR_ATTRIBUTE_LIST        0x00000020U
#define NTFS_ATTR_FILE_NAME             0x00000030U
#define NTFS_ATTR_OBJECT_ID             0x00000040U
#define NTFS_ATTR_SECURITY_DESCRIPTOR   0x00000050U
#define NTFS_ATTR_VOLUME_NAME           0x00000060U
#define NTFS_ATTR_VOLUME_INFORMATION    0x00000070U
#define NTFS_ATTR_DATA                  0x00000080U
#define NTFS_ATTR_INDEX_ROOT            0x00000090U
#define NTFS_ATTR_INDEX_ALLOCATION      0x000000A0U
#define NTFS_ATTR_BITMAP                0x000000B0U
#define NTFS_ATTR_END                   0xFFFFFFFFU

/* Attribute Header Flags */
#define NTFS_ATTR_FLAG_COMPRESSED       0x0001
#define NTFS_ATTR_FLAG_ENCRYPTED        0x4000
#define NTFS_ATTR_FLAG_SPARSE           0x8000

/* $FILE_NAME Namespaces */
#define NTFS_NAMESPACE_POSIX            0
#define NTFS_NAMESPACE_WIN32            1
#define NTFS_NAMESPACE_DOS              2
#define NTFS_NAMESPACE_WIN32_AND_DOS    3

/* $FILE_NAME File Attributes */
#define NTFS_FILE_ATTR_READONLY         0x00000001U
#define NTFS_FILE_ATTR_HIDDEN           0x00000002U
#define NTFS_FILE_ATTR_SYSTEM           0x00000004U
#define NTFS_FILE_ATTR_ARCHIVE          0x00000020U
#define NTFS_FILE_ATTR_DIRECTORY        0x10000000U

/* $I30 directory index flags */
#define NTFS_INDEX_FLAG_LARGE           0x01   /* Uses $INDEX_ALLOCATION */
#define NTFS_INDEX_ENTRY_NODE           0x0001 /* Has child VCN */
#define NTFS_INDEX_ENTRY_END            0x0002 /* End sentinel entry */

#define NTFS_MAX_MFT_RECORD_SIZE        1024U
#define NTFS_MAX_EXTENTS                32
#define NTFS_MAX_FILENAME               64
#define NTFS_PERSISTENT_FSTAB_FILE      ".fstab"

/* NTFS Volume Boot Record */
struct ntfs_vbr {
    uint8_t  jump_boot[3];              /* Boot jump opcode */
    char     oem_id[8];                 /* NTFS OEM signature */
    uint16_t bytes_per_sector;          /* Sector byte size */
    uint8_t  sectors_per_cluster;       /* Sectors per cluster */
    uint16_t reserved_sectors;          /* Always zero */
    uint8_t  zero1[5];                  /* Reserved zeros */
    uint8_t  media_descriptor;          /* Fixed disk 0xF8 */
    uint16_t zero2;                     /* Reserved zero */
    uint16_t sectors_per_track;         /* Geometry sectors */
    uint16_t number_of_heads;           /* Geometry heads */
    uint32_t hidden_sectors;            /* Partition start offset */
    uint32_t zero3;                     /* Reserved zero */
    uint32_t unused_drive_flags;        /* NTFS drive flags */
    uint64_t total_sectors;             /* Total volume sectors */
    uint64_t mft_lcn;                   /* $MFT starting cluster */
    uint64_t mft_mirr_lcn;              /* $MFTMirr starting cluster */
    int8_t   clusters_per_mft_record;   /* Encoded MFT record size */
    uint8_t  reserved0[3];              /* Reserved padding */
    int8_t   clusters_per_index_block;  /* Index block clusters */
    uint8_t  reserved1[3];              /* Reserved padding */
    uint64_t volume_serial_number;      /* 64-bit volume UUID */
    uint32_t checksum;                  /* Header checksum */
    uint8_t  bootstrap_code[426];       /* Bootloader stub bytes */
    uint16_t boot_signature;            /* Boot signature 0xAA55 */
} __attribute__((packed));

/* MFT record header */
struct ntfs_mft_record_header {
    char     magic[4];                  /* "FILE" magic bytes */
    uint16_t usa_offset;                /* Update sequence array offset */
    uint16_t usa_count;                 /* Update sequence entry count */
    uint64_t lsn;                       /* Log sequence number */
    uint16_t sequence_number;           /* Record reuse counter */
    uint16_t hard_link_count;           /* Directory link count */
    uint16_t attrs_offset;              /* First attribute offset */
    uint16_t flags;                     /* Record status flags */
    uint32_t bytes_in_use;              /* Used record bytes */
    uint32_t bytes_allocated;           /* Allocated record bytes */
    uint64_t base_mft_record;           /* Base record reference */
    uint16_t next_attr_id;              /* Next attribute ID */
    uint16_t align_pad;                 /* Alignment padding */
    uint32_t mft_record_number;         /* Self record index */
} __attribute__((packed));

/* Common attribute header */
struct ntfs_attr_header {
    uint32_t type;                      /* Attribute type code */
    uint32_t length;                    /* Total attribute bytes */
    uint8_t  non_resident;              /* Non-resident storage flag */
    uint8_t  name_length;               /* Name UTF-16 length */
    uint16_t name_offset;               /* Attribute name offset */
    uint16_t flags;                     /* Attribute flags */
    uint16_t attr_id;                   /* Unique attribute ID */
} __attribute__((packed));

/* Resident attribute header */
struct ntfs_attr_resident {
    struct ntfs_attr_header common;
    uint32_t value_length;              /* Payload byte length */
    uint16_t value_offset;              /* Payload start offset */
    uint8_t  indexed_flag;              /* Directory indexed flag */
    uint8_t  padding;                   /* Alignment byte */
} __attribute__((packed));

/* Non-resident attribute header */
struct ntfs_attr_nonresident {
    struct ntfs_attr_header common;
    uint64_t start_vcn;                 /* Starting virtual cluster */
    uint64_t last_vcn;                  /* Ending virtual cluster */
    uint16_t runlist_offset;            /* Runlist start offset */
    uint16_t compression_unit;          /* Compression unit shift */
    uint32_t padding;                   /* Reserved padding */
    uint64_t allocated_size;            /* Allocated byte size */
    uint64_t real_size;                 /* Logical file size */
    uint64_t initialized_size;          /* Initialized byte length */
} __attribute__((packed));

/* $STANDARD_INFORMATION payload */
struct ntfs_attr_stdinfo {
    uint64_t creation_time;
    uint64_t altered_time;
    uint64_t mft_changed_time;
    uint64_t read_time;
    uint32_t dos_permissions;
    uint32_t max_versions;
    uint32_t version_num;
    uint32_t class_id;
} __attribute__((packed));

/* $FILE_NAME attribute payload */
struct ntfs_attr_filename {
    uint64_t parent_directory;          /* Parent directory MFT reference */
    uint64_t creation_time;
    uint64_t altered_time;
    uint64_t mft_changed_time;
    uint64_t read_time;
    uint64_t allocated_size;
    uint64_t real_size;
    uint32_t flags;
    uint32_t reparse_value;
    uint8_t  name_length;               /* UTF-16 character count */
    uint8_t  name_namespace;            /* Filename namespace ID */
    uint16_t name[];                    /* UTF-16LE filename array */
} __attribute__((packed));

/* Directory index header */
struct ntfs_index_header {
    uint32_t entries_offset;            /* Offset to first entry */
    uint32_t index_length;              /* Used index bytes */
    uint32_t allocated_size;            /* Allocated index bytes */
    uint8_t  flags;                     /* Small or large index */
    uint8_t  reserved[3];
} __attribute__((packed));

struct ntfs_index_root {
    uint32_t attr_type;                 /* Indexed attribute type */
    uint32_t collation_rule;            /* Filename collation rule */
    uint32_t index_block_size;          /* Index block bytes */
    int8_t   clusters_per_index_block;  /* Clusters per block */
    uint8_t  reserved[3];
    struct ntfs_index_header index_hdr;
} __attribute__((packed));

struct ntfs_indx_block_header {
    char     magic[4];                  /* "INDX" magic bytes */
    uint16_t usa_offset;                /* Update sequence offset */
    uint16_t usa_count;                 /* Update sequence count */
    uint64_t lsn;
    uint64_t index_block_vcn;
    struct ntfs_index_header index_hdr; /* Embedded index header */
} __attribute__((packed));

struct ntfs_index_entry_header {
    uint64_t mft_reference;             /* File MFT reference */
    uint16_t entry_length;              /* Aligned entry bytes */
    uint16_t key_length;                /* $FILE_NAME payload bytes */
    uint16_t index_flags;               /* Entry status flags */
    uint16_t reserved;
} __attribute__((packed));

/* Decoded physical cluster extent */
struct ntfs_extent {
    uint64_t lcn;                       /* Physical cluster number */
    uint64_t cluster_count;             /* Contiguous cluster count */
};

/* Mounted NTFS volume state */
struct ntfs_volume_info {
    uint8_t  mounted;
    uint8_t  newly_formatted;           /* Auto-formatted on boot */
    int      slot;                      /* Active ATA slot */
    uint64_t part_start_lba;            /* Partition start LBA */
    uint16_t bytes_per_sector;
    uint32_t sectors_per_cluster;
    uint32_t bytes_per_cluster;
    uint32_t mft_record_size;
    uint32_t index_block_size;
    uint64_t total_sectors;
    uint64_t total_clusters;
    uint64_t mft_lcn;
    uint64_t mft_mirr_lcn;
    uint64_t mft_start_lba;
    uint64_t mft_total_records;
    uint64_t volume_serial;
    char     uuid_str[17];              /* Uppercase hex volume UUID */
    char     volume_label[32];          /* Volume label text */
};

/* Drive blkid probe result */
struct ntfs_probe_info {
    uint8_t  valid_ntfs;
    uint8_t  has_persistent_fstab;
    uint64_t part_start_lba;
    uint64_t volume_serial;
    char     uuid_str[17];
    char     volume_label[32];
};

/* File entry metadata */
struct ntfs_file_info {
    uint64_t mft_record;
    char     name[NTFS_MAX_FILENAME];
    uint64_t real_size;
    uint64_t allocated_size;
    uint8_t  is_directory;
    uint8_t  is_resident;
};

/* Volume and automount API */
int ntfs_init(void);
int ntfs_init_slot(int slot, int quiet);
int ntfs_automount(void);
int ntfs_format_slot(int slot, const char *volume_label);
int ntfs_probe_slot(int slot, struct ntfs_probe_info *out);

int ntfs_is_mounted(void);
const struct ntfs_volume_info *ntfs_get_volume_info(void);

int  ntfs_get_volume_label(char *out, size_t max_len);
int  ntfs_set_volume_label(const char *label);
void ntfs_format_uuid_hex(uint64_t serial, char out_hex17[17]);
int  ntfs_persist_fstab(const char *fstab_text);

/* MFT and runlist operations */
int ntfs_read_mft_record(uint64_t record_num, void *buf_out);
int ntfs_write_mft_record(uint64_t record_num, const void *buf_in);
int ntfs_decode_runlist(const uint8_t *runlist, size_t max_bytes,
                        struct ntfs_extent *extents, int max_extents);
int ntfs_encode_runlist(const struct ntfs_extent *extents, int extent_count,
                        uint8_t *out_buf, size_t max_bytes);

/* File read and write API */
int     ntfs_find_file(const char *filename, struct ntfs_file_info *out_info);
int64_t ntfs_read_file(const char *filename, void *buffer, size_t max_size);
int     ntfs_write_file(const char *filename, const void *data, size_t size);
int     ntfs_create_file(const char *filename);
int     ntfs_write_or_create_file(const char *filename, const void *data, size_t size);
int     ntfs_list_root(struct ntfs_file_info *entries, int max_entries);

/* Console diagnostics */
void ntfs_print_info(void);
void ntfs_print_blkid(void);
void ntfs_print_root_dir(void);

#endif /* NTFS_H */
