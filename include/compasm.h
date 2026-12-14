#ifndef COMPASM_H
#define COMPASM_H

#include "types.h"
#include "fs.h"

/* Object format (DASO) and Executable format (DASX) magic tags */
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
    char magic[4];       /* "DASX" */
    uint16_t version;    /* 1 */
    uint16_t flags;      /* bit0=PIC, bit1=optimized */
    uint32_t entry_off;  /* offset in text */
    uint32_t text_size;  /* executable code bytes */
    uint32_t data_size;  /* data section bytes */
    uint32_t checksum;   /* FNV-1a checksum of text+pad+data */
} __attribute__((packed));

struct daso_header {
    char magic[4];       /* "DASO" */
    uint16_t version;    /* 1 */
    uint16_t flags;      /* bit0=optimized */
    uint32_t text_size;
    uint32_t data_size;
    uint32_t sym_count;
    uint32_t reloc_count;
    uint32_t entry_off;
} __attribute__((packed));

struct compasm_error {
    int line;                           /* 1-based line number */
    char msg[COMPASM_ERR_MSG_LEN];      /* human-readable diagnostic */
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

/* Check if a filesystem file is a valid DASX executable */
int compasm_is_dasx(const char *data, size_t size);

/* Fast in-memory syntax & semantic check (used live by 'em' editor!) */
int compasm_check_buffer(const char *filename, const char *src, size_t src_len,
                         struct compasm_diag_report *out_report);

/* Access last compiler diagnostic report (for 'em' auto-jump to error line) */
const struct compasm_diag_report *compasm_get_last_diag(void);

/* Execute a compiled DASX program file from RAMFS/NTFS */
int compasm_exec_file(const char *resolved_path, int quiet);

/* Compile (and optionally run) from a resolved path (used by shell and 'em') */
int compasm_compile_file(const char *resolved_src, const char *resolved_out,
                         int opt_level, int keep_obj, int dump_hex,
                         int check_only, int run_after, int quiet);

/* Main shell command handler: compasm [options] <file.asm> */
int cmd_compasm(int argc, char **argv, const char *cwd);

#endif
