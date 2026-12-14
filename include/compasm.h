#ifndef COMPASM_H
#define COMPASM_H

#include "types.h"
#include "fs.h"

/* DASO and DASX magic tags */
#define DASO_MAGIC_0 'D'
#define DASO_MAGIC_1 'A'
#define DASO_MAGIC_2 'S'
#define DASO_MAGIC_3 'O'

#define DASX_MAGIC_0 'D'
#define DASX_MAGIC_1 'A'
#define DASX_MAGIC_2 'S'
#define DASX_MAGIC_3 'X'

#define COMPASM_MAX_ERRORS 32
#define COMPASM_ERR_MSG_LEN 72

struct dasx_header {
    char magic[4];       /* DASX magic bytes */
    uint16_t version;    /* Format version */
    uint16_t flags;      /* Executable flags bitmask */
    uint32_t entry_off;  /* Entry offset in .text */
    uint32_t text_size;  /* Code section bytes */
    uint32_t data_size;  /* Data section bytes */
    uint32_t checksum;   /* Payload FNV-1a checksum */
} __attribute__((packed));

struct daso_header {
    char magic[4];       /* DASO magic bytes */
    uint16_t version;    /* Format version */
    uint16_t flags;      /* Object flags bitmask */
    uint32_t text_size;
    uint32_t data_size;
    uint32_t sym_count;
    uint32_t reloc_count;
    uint32_t entry_off;
} __attribute__((packed));

struct compasm_error {
    int line;                           /* 1-based line number */
    char msg[COMPASM_ERR_MSG_LEN];      /* Error message text */
};

struct compasm_diag_report {
    char filename[FS_MAX_PATH];
    int error_count;
    struct compasm_error errors[COMPASM_MAX_ERRORS];
};

struct compasm_stats {
    uint32_t raw_text_bytes;
    uint32_t opt_text_bytes;
    uint32_t data_bytes;
    uint32_t sym_count;
    uint32_t reloc_count;
    uint32_t opt_folded;
    uint32_t opt_removed;
    uint32_t opt_shrunk;
    uint32_t opt_branches;
    uint64_t compile_cycles;
    int opt_level;
};

/* Check valid DASX binary header */
int compasm_is_dasx(const char *data, size_t size);

/* Validate ASM buffer in memory */
int compasm_check_buffer(const char *filename, const char *src, size_t src_len,
                         struct compasm_diag_report *out_report);

/* Return last compiler diagnostic report */
const struct compasm_diag_report *compasm_get_last_diag(void);

/* Execute compiled DASX file */
int compasm_exec_file(const char *resolved_path, int quiet);

/* Compile ASM file to DASX */
int compasm_compile_file(const char *resolved_src, const char *resolved_out,
                         int opt_level, int keep_obj, int dump_hex,
                         int check_only, int run_after, int quiet);

/* Shell handler for compasm command */
int cmd_compasm(int argc, char **argv, const char *cwd);

#endif
