#include "compasm.h"
#include "wrk.h"
#include "vga.h"
#include "fs.h"
#include "heap.h"
#include "idt.h"
#include "io.h"
#include "string.h"
#include "types.h"

/* Optimizing x86_64 assembler and linker */

#define MAX_INSNS   320
#define MAX_SYMS    128
#define MAX_RELOCS  256
#define MAX_TEXT    3072
#define MAX_DATA    2048
#define MAX_NAME    32

enum sec_kind {
    SEC_TEXT = 0,
    SEC_DATA = 1
};

enum sym_kind {
    SYM_LABEL = 0,
    SYM_EQU   = 1
};

struct asm_sym {
    char name[MAX_NAME];
    int kind;       /* Label or constant */
    int section;    /* Text or data section */
    int64_t value;  /* Offset or constant value */
    int defined;
    int is_global;
    int line;
};

enum op_kind {
    OP_NONE = 0,
    OP_REG,
    OP_IMM,
    OP_SYM,
    OP_MEM
};

struct asm_operand {
    int kind;
    int reg;        /* Register index 0..15 */
    int reg_size;   /* Register byte width */
    int is_high8;   /* High 8-bit register flag */
    int mem_size;   /* Memory operand byte width */
    int has_base;
    int base_reg;
    int has_index;
    int index_reg;
    int scale;      /* Index scale factor */
    int is_rip_rel;
    int64_t imm;    /* Immediate or displacement */
    int sym_idx;    /* Symbol index or -1 */
};

enum insn_op {
    OPK_NONE = 0,
    OPK_LABEL,
    OPK_MOV, OPK_LEA, OPK_XCHG, OPK_MOVZX, OPK_MOVSX, OPK_MOVSXD,
    OPK_ADD, OPK_OR, OPK_ADC, OPK_SBB, OPK_AND, OPK_SUB, OPK_XOR, OPK_CMP,
    OPK_TEST,
    OPK_INC, OPK_DEC, OPK_NEG, OPK_NOT,
    OPK_MUL, OPK_IMUL, OPK_DIV, OPK_IDIV,
    OPK_ROL, OPK_ROR, OPK_SHL, OPK_SHR, OPK_SAR,
    OPK_PUSH, OPK_POP,
    OPK_JMP, OPK_JCC, OPK_CALL, OPK_LOOP,
    OPK_RET, OPK_NOP, OPK_INT, OPK_SYSCALL,
    OPK_RDTSC, OPK_CPUID,
    OPK_CBW, OPK_CWDE, OPK_CDQE, OPK_CQO,
    OPK_CLC, OPK_STC, OPK_CLD, OPK_STD, OPK_PAUSE
};

struct asm_insn {
    int op;
    int cc;             /* Jcc condition code */
    int line;           /* 1-based source line */
    int sym_idx;        /* Label symbol index */
    int op_count;
    struct asm_operand ops[3];
    uint32_t offset;    /* Byte offset in .text */
    uint8_t size;       /* Encoded instruction bytes */
    uint8_t is_short;   /* Short rel8 branch flag */
    uint8_t deleted;    /* Removed by optimizer */
};

enum reloc_kind {
    RELOC_REL8_TEXT = 0,
    RELOC_REL32_TEXT,
    RELOC_RIP32_ANY
};

struct asm_reloc {
    uint32_t offset;    /* Patch offset in .text */
    uint32_t next_ip;   /* Next instruction offset */
    int sym_idx;
    int kind;
    int64_t addend;
    int line;
};

struct daso_sym_disk {
    char name[24];
    uint32_t value;
    uint8_t section;
    uint8_t flags;
    uint16_t pad;
} __attribute__((packed));

struct daso_reloc_disk {
    uint32_t offset;
    uint32_t sym_idx;
    uint8_t kind;
    uint8_t pad[3];
} __attribute__((packed));

struct compasm_ctx {
    struct asm_insn insns[MAX_INSNS];
    int insn_count;

    struct asm_sym syms[MAX_SYMS];
    int sym_count;

    struct asm_reloc relocs[MAX_RELOCS];
    int reloc_count;

    uint8_t text[MAX_TEXT];
    uint32_t text_len;

    uint8_t data[MAX_DATA];
    uint32_t data_len;

    int cur_section;
    int opt_level;
    int entry_sym;

    struct compasm_diag_report diag;
    struct compasm_stats stats;
};

static struct compasm_diag_report g_last_diag;

/* Low-level utility helpers */

static void sound_err_beep(void) {
    uint32_t div = 1193180 / 3000;
    outb(0x43, 0xB6);
    outb(0x42, (uint8_t)(div & 0xFF));
    outb(0x42, (uint8_t)((div >> 8) & 0xFF));
    uint8_t tmp = inb(0x61);
    if ((tmp & 3) != 3) {
        outb(0x61, (uint8_t)(tmp | 3));
    }
    for (volatile int i = 0; i < 1000; i++) {
        io_wait();
    }
    outb(0x61, (uint8_t)(inb(0x61) & ~3));
}

static uint64_t read_tsc64(void) {
    uint32_t lo = 0, hi = 0;
    __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi));
    return ((uint64_t)hi << 32) | lo;
}

static uint32_t fnv1a_32(const uint8_t *buf, size_t len) {
    uint32_t h = 2166136261U;
    for (size_t i = 0; i < len; i++) {
        h ^= (uint32_t)buf[i];
        h *= 16777619U;
    }
    return h;
}

static int is_digit_c(char c) {
    return (c >= '0' && c <= '9');
}

static int is_hex_c(char c) {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

static int is_ident_start(char c) {
    return isalpha(c) || c == '_' || c == '.';
}

static int is_ident_char(char c) {
    return isalpha(c) || is_digit_c(c) || c == '_' || c == '.';
}

static int strcasecmp_local(const char *a, const char *b) {
    while (*a && *b) {
        int ca = tolower((unsigned char)*a);
        int cb = tolower((unsigned char)*b);
        if (ca != cb) return ca - cb;
        a++;
        b++;
    }
    return tolower((unsigned char)*a) - tolower((unsigned char)*b);
}

static void add_error(struct compasm_ctx *ctx, int line, const char *msg) {
    if (ctx->diag.error_count >= COMPASM_MAX_ERRORS) {
        return;
    }
    /* Deduplicate errors per line */
    if (ctx->diag.error_count > 0 &&
        ctx->diag.errors[ctx->diag.error_count - 1].line == line) {
        return;
    }
    struct compasm_error *e = &ctx->diag.errors[ctx->diag.error_count++];
    e->line = line;
    strncpy(e->msg, msg, COMPASM_ERR_MSG_LEN - 1);
    e->msg[COMPASM_ERR_MSG_LEN - 1] = '\0';
}

static void add_error2(struct compasm_ctx *ctx, int line, const char *prefix, const char *tok) {
    char buf[COMPASM_ERR_MSG_LEN];
    buf[0] = '\0';
    strncat(buf, prefix, sizeof(buf) - 1);
    if (tok && tok[0]) {
        strncat(buf, " '", sizeof(buf) - strlen(buf) - 1);
        strncat(buf, tok, sizeof(buf) - strlen(buf) - 1);
        strncat(buf, "'", sizeof(buf) - strlen(buf) - 1);
    }
    add_error(ctx, line, buf);
}

static int find_sym(struct compasm_ctx *ctx, const char *name) {
    for (int i = 0; i < ctx->sym_count; i++) {
        if (strcmp(ctx->syms[i].name, name) == 0) {
            return i;
        }
    }
    return -1;
}

static int get_or_add_sym(struct compasm_ctx *ctx, const char *name, int line) {
    int idx = find_sym(ctx, name);
    if (idx >= 0) {
        return idx;
    }
    if (ctx->sym_count >= MAX_SYMS) {
        add_error(ctx, line, "symbol table full (max 128 symbols)");
        return -1;
    }
    idx = ctx->sym_count++;
    struct asm_sym *s = &ctx->syms[idx];
    memset(s, 0, sizeof(*s));
    strncpy(s->name, name, MAX_NAME - 1);
    s->name[MAX_NAME - 1] = '\0';
    s->line = line;
    return idx;
}

/* Register and mnemonic tables */

struct reg_desc {
    const char *name;
    int id;
    int size;
    int high8;
};

static const struct reg_desc g_regs[] = {
    {"rax", 0, 8, 0}, {"rcx", 1, 8, 0}, {"rdx", 2, 8, 0}, {"rbx", 3, 8, 0},
    {"rsp", 4, 8, 0}, {"rbp", 5, 8, 0}, {"rsi", 6, 8, 0}, {"rdi", 7, 8, 0},
    {"r8",  8, 8, 0}, {"r9",  9, 8, 0}, {"r10", 10, 8, 0}, {"r11", 11, 8, 0},
    {"r12", 12, 8, 0}, {"r13", 13, 8, 0}, {"r14", 14, 8, 0}, {"r15", 15, 8, 0},

    {"eax", 0, 4, 0}, {"ecx", 1, 4, 0}, {"edx", 2, 4, 0}, {"ebx", 3, 4, 0},
    {"esp", 4, 4, 0}, {"ebp", 5, 4, 0}, {"esi", 6, 4, 0}, {"edi", 7, 4, 0},
    {"r8d", 8, 4, 0}, {"r9d", 9, 4, 0}, {"r10d", 10, 4, 0}, {"r11d", 11, 4, 0},
    {"r12d", 12, 4, 0}, {"r13d", 13, 4, 0}, {"r14d", 14, 4, 0}, {"r15d", 15, 4, 0},

    {"ax",  0, 2, 0}, {"cx",  1, 2, 0}, {"dx",  2, 2, 0}, {"bx",  3, 2, 0},
    {"sp",  4, 2, 0}, {"bp",  5, 2, 0}, {"si",  6, 2, 0}, {"di",  7, 2, 0},
    {"r8w", 8, 2, 0}, {"r9w", 9, 2, 0}, {"r10w", 10, 2, 0}, {"r11w", 11, 2, 0},
    {"r12w", 12, 2, 0}, {"r13w", 13, 2, 0}, {"r14w", 14, 2, 0}, {"r15w", 15, 2, 0},

    {"al",  0, 1, 0}, {"cl",  1, 1, 0}, {"dl",  2, 1, 0}, {"bl",  3, 1, 0},
    {"spl", 4, 1, 0}, {"bpl", 5, 1, 0}, {"sil", 6, 1, 0}, {"dil", 7, 1, 0},
    {"ah",  4, 1, 1}, {"ch",  5, 1, 1}, {"dh",  6, 1, 1}, {"bh",  7, 1, 1},
    {"r8b", 8, 1, 0}, {"r9b", 9, 1, 0}, {"r10b", 10, 1, 0}, {"r11b", 11, 1, 0},
    {"r12b", 12, 1, 0}, {"r13b", 13, 1, 0}, {"r14b", 14, 1, 0}, {"r15b", 15, 1, 0},
    {NULL, 0, 0, 0}
};

static int lookup_reg(const char *name, int *id, int *size, int *high8) {
    for (int i = 0; g_regs[i].name != NULL; i++) {
        if (strcasecmp_local(name, g_regs[i].name) == 0) {
            if (id) *id = g_regs[i].id;
            if (size) *size = g_regs[i].size;
            if (high8) *high8 = g_regs[i].high8;
            return 1;
        }
    }
    return 0;
}

struct mnem_desc {
    const char *name;
    int op;
    int cc;
};

static const struct mnem_desc g_mnems[] = {
    {"mov", OPK_MOV, 0}, {"lea", OPK_LEA, 0}, {"xchg", OPK_XCHG, 0},
    {"movzx", OPK_MOVZX, 0}, {"movsx", OPK_MOVSX, 0}, {"movsxd", OPK_MOVSXD, 0},
    {"add", OPK_ADD, 0}, {"or", OPK_OR, 0}, {"adc", OPK_ADC, 0}, {"sbb", OPK_SBB, 0},
    {"and", OPK_AND, 0}, {"sub", OPK_SUB, 0}, {"xor", OPK_XOR, 0}, {"cmp", OPK_CMP, 0},
    {"test", OPK_TEST, 0},
    {"inc", OPK_INC, 0}, {"dec", OPK_DEC, 0}, {"neg", OPK_NEG, 0}, {"not", OPK_NOT, 0},
    {"mul", OPK_MUL, 0}, {"imul", OPK_IMUL, 0}, {"div", OPK_DIV, 0}, {"idiv", OPK_IDIV, 0},
    {"rol", OPK_ROL, 0}, {"ror", OPK_ROR, 0},
    {"shl", OPK_SHL, 0}, {"sal", OPK_SHL, 0}, {"shr", OPK_SHR, 0}, {"sar", OPK_SAR, 0},
    {"push", OPK_PUSH, 0}, {"pop", OPK_POP, 0},
    {"jmp", OPK_JMP, 0}, {"call", OPK_CALL, 0}, {"loop", OPK_LOOP, 0},
    {"ret", OPK_RET, 0}, {"nop", OPK_NOP, 0}, {"int", OPK_INT, 0}, {"syscall", OPK_SYSCALL, 0},
    {"rdtsc", OPK_RDTSC, 0}, {"cpuid", OPK_CPUID, 0},
    {"cbw", OPK_CBW, 0}, {"cwde", OPK_CWDE, 0}, {"cdqe", OPK_CDQE, 0}, {"cqo", OPK_CQO, 0},
    {"clc", OPK_CLC, 0}, {"stc", OPK_STC, 0}, {"cld", OPK_CLD, 0}, {"std", OPK_STD, 0},
    {"pause", OPK_PAUSE, 0},

    /* Conditional jump mnemonics */
    {"jo",   OPK_JCC, 0x0}, {"jno",  OPK_JCC, 0x1},
    {"jb",   OPK_JCC, 0x2}, {"jc",   OPK_JCC, 0x2}, {"jnae", OPK_JCC, 0x2},
    {"jae",  OPK_JCC, 0x3}, {"jnb",  OPK_JCC, 0x3}, {"jnc",  OPK_JCC, 0x3},
    {"je",   OPK_JCC, 0x4}, {"jz",   OPK_JCC, 0x4},
    {"jne",  OPK_JCC, 0x5}, {"jnz",  OPK_JCC, 0x5},
    {"jbe",  OPK_JCC, 0x6}, {"jna",  OPK_JCC, 0x6},
    {"ja",   OPK_JCC, 0x7}, {"jnbe", OPK_JCC, 0x7},
    {"js",   OPK_JCC, 0x8}, {"jns",  OPK_JCC, 0x9},
    {"jp",   OPK_JCC, 0xA}, {"jpe",  OPK_JCC, 0xA},
    {"jnp",  OPK_JCC, 0xB}, {"jpo",  OPK_JCC, 0xB},
    {"jl",   OPK_JCC, 0xC}, {"jnge", OPK_JCC, 0xC},
    {"jge",  OPK_JCC, 0xD}, {"jnl",  OPK_JCC, 0xD},
    {"jle",  OPK_JCC, 0xE}, {"jng",  OPK_JCC, 0xE},
    {"jg",   OPK_JCC, 0xF}, {"jnle", OPK_JCC, 0xF},
    {NULL, 0, 0}
};

static int lookup_mnem(const char *name, int *op, int *cc) {
    for (int i = 0; g_mnems[i].name != NULL; i++) {
        if (strcasecmp_local(name, g_mnems[i].name) == 0) {
            *op = g_mnems[i].op;
            *cc = g_mnems[i].cc;
            return 1;
        }
    }
    return 0;
}

/* Constant and symbol expression parser */

struct expr_state {
    struct compasm_ctx *ctx;
    const char *p;
    int line;
    int err;
    int has_sym;
    int sym_idx;
};

static void expr_skip(struct expr_state *es) {
    while (*es->p == ' ' || *es->p == '\t') es->p++;
}

static int ctx_sym_is_const(const struct asm_sym *s) {
    return (s->defined && s->kind == SYM_EQU);
}

static int64_t expr_parse_add(struct expr_state *es);

static int64_t expr_parse_atom(struct expr_state *es) {
    expr_skip(es);
    if (*es->p == '+') {
        es->p++;
        return expr_parse_atom(es);
    }
    if (*es->p == '-') {
        es->p++;
        return -expr_parse_atom(es);
    }
    if (*es->p == '~') {
        es->p++;
        return ~expr_parse_atom(es);
    }
    if (*es->p == '(') {
        es->p++;
        int64_t v = expr_parse_add(es);
        expr_skip(es);
        if (*es->p == ')') {
            es->p++;
        } else {
            es->err = 1;
            add_error(es->ctx, es->line, "missing closing ')' in expression");
        }
        return v;
    }
    /* Character literal */
    if (*es->p == '\'') {
        es->p++;
        int64_t ch = 0;
        if (*es->p == '\\' && es->p[1]) {
            es->p++;
            char e = *es->p++;
            if (e == 'n') ch = '\n';
            else if (e == 'r') ch = '\r';
            else if (e == 't') ch = '\t';
            else if (e == '0') ch = 0;
            else ch = (uint8_t)e;
        } else if (*es->p && *es->p != '\'') {
            ch = (uint8_t)*es->p++;
        } else {
            es->err = 1;
            add_error(es->ctx, es->line, "empty character literal");
            return 0;
        }
        if (*es->p != '\'') {
            es->err = 1;
            add_error(es->ctx, es->line, "unterminated character literal");
            return 0;
        }
        es->p++;
        return ch;
    }
    /* Current section offset */
    if (*es->p == '$' && !is_hex_c(es->p[1])) {
        es->p++;
        if (es->ctx->cur_section == SEC_DATA) {
            return (int64_t)es->ctx->data_len;
        }
        return (int64_t)es->ctx->text_len;
    }
    /* Parse numeric literal */
    if (is_digit_c(*es->p)) {
        if (es->p[0] == '0' && (es->p[1] == 'x' || es->p[1] == 'X')) {
            es->p += 2;
            if (!is_hex_c(*es->p)) {
                es->err = 1;
                add_error(es->ctx, es->line, "invalid hex literal");
                return 0;
            }
            uint64_t v = 0;
            while (is_hex_c(*es->p)) {
                char c = *es->p++;
                v <<= 4;
                if (c >= '0' && c <= '9') v |= (uint64_t)(c - '0');
                else if (c >= 'a' && c <= 'f') v |= (uint64_t)(c - 'a' + 10);
                else v |= (uint64_t)(c - 'A' + 10);
            }
            return (int64_t)v;
        }
        if (es->p[0] == '0' && (es->p[1] == 'b' || es->p[1] == 'B')) {
            es->p += 2;
            if (*es->p != '0' && *es->p != '1') {
                es->err = 1;
                add_error(es->ctx, es->line, "invalid binary literal");
                return 0;
            }
            uint64_t v = 0;
            while (*es->p == '0' || *es->p == '1' || *es->p == '_') {
                if (*es->p != '_') {
                    v = (v << 1) | (uint64_t)(*es->p - '0');
                }
                es->p++;
            }
            return (int64_t)v;
        }
        /* Parse trailing 'h' hex literal */
        const char *scan = es->p;
        while (is_hex_c(*scan)) scan++;
        if ((*scan == 'h' || *scan == 'H') && !is_ident_char(scan[1])) {
            uint64_t v = 0;
            while (es->p < scan) {
                char c = *es->p++;
                v <<= 4;
                if (c >= '0' && c <= '9') v |= (uint64_t)(c - '0');
                else if (c >= 'a' && c <= 'f') v |= (uint64_t)(c - 'a' + 10);
                else v |= (uint64_t)(c - 'A' + 10);
            }
            es->p++; /* Skip hex suffix */
            return (int64_t)v;
        }
        uint64_t v = 0;
        while (is_digit_c(*es->p)) {
            v = v * 10ULL + (uint64_t)(*es->p++ - '0');
        }
        return (int64_t)v;
    }
    /* Resolve identifier or symbol */
    if (is_ident_start(*es->p)) {
        char name[MAX_NAME];
        size_t n = 0;
        while (is_ident_char(*es->p)) {
            if (n < MAX_NAME - 1) name[n++] = *es->p;
            es->p++;
        }
        name[n] = '\0';
        int idx = find_sym(es->ctx, name);
        if (idx >= 0 && ctx_sym_is_const(&es->ctx->syms[idx])) {
            return es->ctx->syms[idx].value;
        }
        /* Resolve defined .data label offset */
        if (idx >= 0 && es->ctx->syms[idx].defined &&
            es->ctx->syms[idx].section == SEC_DATA &&
            es->ctx->cur_section == SEC_DATA) {
            return es->ctx->syms[idx].value;
        }
        idx = get_or_add_sym(es->ctx, name, es->line);
        if (idx < 0) {
            es->err = 1;
            return 0;
        }
        es->has_sym = 1;
        es->sym_idx = idx;
        return 0;
    }

    es->err = 1;
    add_error(es->ctx, es->line, "unexpected token in expression");
    return 0;
}

static int64_t expr_parse_mul(struct expr_state *es) {
    int64_t v = expr_parse_atom(es);
    while (!es->err) {
        expr_skip(es);
        char op = *es->p;
        if (op == '*' || op == '/') {
            es->p++;
            int64_t rhs = expr_parse_atom(es);
            if (es->err) break;
            if (op == '*') v *= rhs;
            else {
                if (rhs == 0) {
                    es->err = 1;
                    add_error(es->ctx, es->line, "division by zero in constant expression");
                    break;
                }
                if (v == (-9223372036854775807LL - 1LL) && rhs == -1) {
                    es->err = 1;
                    add_error(es->ctx, es->line, "signed division overflow in expression");
                    break;
                }
                v /= rhs;
            }
        } else {
            break;
        }
    }
    return v;
}

static int64_t expr_parse_add(struct expr_state *es) {
    int64_t v = expr_parse_mul(es);
    while (!es->err) {
        expr_skip(es);
        char op = *es->p;
        if (op == '+' || op == '-') {
            es->p++;
            int64_t rhs = expr_parse_mul(es);
            if (es->err) break;
            if (op == '+') v += rhs;
            else v -= rhs;
        } else {
            break;
        }
    }
    return v;
}

/* Operand parser */

static const char *skip_ws(const char *p) {
    while (*p == ' ' || *p == '\t') p++;
    return p;
}

static int read_word(const char **pp, char *out, size_t max_len) {
    const char *p = skip_ws(*pp);
    size_t n = 0;
    if (!is_ident_start(*p) && *p != '%') {
        return 0;
    }
    while (is_ident_char(*p) || (*p == '%' && n == 0)) {
        if (n < max_len - 1) out[n++] = *p;
        p++;
    }
    out[n] = '\0';
    *pp = p;
    return (n > 0);
}

static int parse_mem_operand(struct compasm_ctx *ctx, const char *inner, int line,
                             int mem_size, struct asm_operand *out) {
    memset(out, 0, sizeof(*out));
    out->kind = OP_MEM;
    out->mem_size = mem_size;
    out->sym_idx = -1;
    out->scale = 1;

    const char *p = skip_ws(inner);
    if (*p == '\0') {
        add_error(ctx, line, "empty memory operand '[]'");
        return -1;
    }

    /* Parse optional rel prefix */
    const char *save = p;
    char w[MAX_NAME];
    if (read_word(&p, w, sizeof(w)) && strcasecmp_local(w, "rel") == 0) {
        out->is_rip_rel = 1;
    } else {
        p = save;
    }

    int sign = 1;
    int terms = 0;
    while (*p) {
        p = skip_ws(p);
        if (*p == '\0') break;
        if (terms > 0) {
            if (*p == '+') { sign = 1; p++; }
            else if (*p == '-') { sign = -1; p++; }
            else {
                add_error(ctx, line, "expected '+' or '-' inside memory operand");
                return -1;
            }
            p = skip_ws(p);
        } else {
            if (*p == '+') { sign = 1; p++; p = skip_ws(p); }
            else if (*p == '-') { sign = -1; p++; p = skip_ws(p); }
        }
        terms++;

        /* Match 64-bit address register */
        const char *tp = p;
        if (read_word(&tp, w, sizeof(w))) {
            int rid = 0, rsz = 0, rh8 = 0;
            if (lookup_reg(w, &rid, &rsz, &rh8)) {
                if (rsz != 8) {
                    add_error2(ctx, line, "64-bit register required in memory address", w);
                    return -1;
                }
                if (sign < 0) {
                    add_error(ctx, line, "cannot subtract register in memory operand");
                    return -1;
                }
                p = skip_ws(tp);
                int sc = 1;
                if (*p == '*') {
                    p = skip_ws(p + 1);
                    if (*p == '1' || *p == '2' || *p == '4' || *p == '8') {
                        sc = *p - '0';
                        p++;
                    } else {
                        add_error(ctx, line, "memory index scale must be 1, 2, 4, or 8");
                        return -1;
                    }
                    if (out->has_index) {
                        add_error(ctx, line, "multiple index registers in memory operand");
                        return -1;
                    }
                    if (rid == 4) {
                        add_error(ctx, line, "rsp cannot be used as scaled index register");
                        return -1;
                    }
                    out->has_index = 1;
                    out->index_reg = rid;
                    out->scale = sc;
                } else {
                    if (!out->has_base) {
                        out->has_base = 1;
                        out->base_reg = rid;
                    } else if (!out->has_index) {
                        if (rid == 4) {
                            /* Keep rsp as base register */
                            out->has_index = 1;
                            out->index_reg = out->base_reg;
                            out->scale = 1;
                            out->base_reg = rid;
                        } else {
                            out->has_index = 1;
                            out->index_reg = rid;
                            out->scale = 1;
                        }
                    } else {
                        add_error(ctx, line, "too many registers in memory operand");
                        return -1;
                    }
                }
                continue;
            }
        }

        /* Parse displacement or symbol */
        struct expr_state es;
        es.ctx = ctx;
        es.p = p;
        es.line = line;
        es.err = 0;
        es.has_sym = 0;
        es.sym_idx = -1;
        int64_t val = expr_parse_mul(&es);
        if (es.err) return -1;
        if (es.has_sym) {
            if (sign < 0) {
                add_error(ctx, line, "cannot negate symbol in memory operand");
                return -1;
            }
            if (out->sym_idx >= 0) {
                add_error(ctx, line, "multiple symbols in memory operand");
                return -1;
            }
            out->sym_idx = es.sym_idx;
            out->is_rip_rel = 1;
        } else {
            out->imm += sign * val;
        }
        p = es.p;
    }

    if (out->is_rip_rel && (out->has_base || out->has_index)) {
        add_error(ctx, line, "cannot combine RIP-relative symbol with base/index register");
        return -1;
    }
    return 0;
}

static int parse_operand(struct compasm_ctx *ctx, const char *str, int line,
                         struct asm_operand *out) {
    memset(out, 0, sizeof(*out));
    out->sym_idx = -1;

    const char *p = skip_ws(str);
    if (*p == '\0') {
        add_error(ctx, line, "missing operand");
        return -1;
    }

    /* Parse optional memory size keyword */
    int mem_size = 0;
    const char *save = p;
    char w[MAX_NAME];
    if (read_word(&p, w, sizeof(w))) {
        if (strcasecmp_local(w, "byte") == 0) mem_size = 1;
        else if (strcasecmp_local(w, "word") == 0) mem_size = 2;
        else if (strcasecmp_local(w, "dword") == 0) mem_size = 4;
        else if (strcasecmp_local(w, "qword") == 0) mem_size = 8;
        else p = save;

        if (mem_size > 0) {
            const char *p2 = skip_ws(p);
            const char *s2 = p2;
            char w2[MAX_NAME];
            if (read_word(&p2, w2, sizeof(w2)) && strcasecmp_local(w2, "ptr") == 0) {
                p = skip_ws(p2);
            } else {
                p = s2;
            }
            if (*p != '[') {
                add_error(ctx, line, "size specifier must precede '[...]' memory operand");
                return -1;
            }
        }
    }

    /* Parse bracketed memory operand */
    if (*p == '[') {
        const char *end = strchr(p + 1, ']');
        if (!end) {
            add_error(ctx, line, "missing closing ']' in memory operand");
            return -1;
        }
        const char *trail = skip_ws(end + 1);
        if (*trail != '\0') {
            add_error(ctx, line, "unexpected trailing characters after ']'");
            return -1;
        }
        char inner[96];
        size_t ilen = (size_t)(end - (p + 1));
        if (ilen >= sizeof(inner)) ilen = sizeof(inner) - 1;
        memcpy(inner, p + 1, ilen);
        inner[ilen] = '\0';
        return parse_mem_operand(ctx, inner, line, mem_size, out);
    }

    /* Match standalone register */
    const char *tp = p;
    if (read_word(&tp, w, sizeof(w))) {
        const char *after = skip_ws(tp);
        if (*after == '\0') {
            int rid = 0, rsz = 0, rh8 = 0;
            if (lookup_reg(w, &rid, &rsz, &rh8)) {
                out->kind = OP_REG;
                out->reg = rid;
                out->reg_size = rsz;
                out->is_high8 = rh8;
                return 0;
            }
        }
    }

    /* Parse constant or symbol */
    struct expr_state es;
    es.ctx = ctx;
    es.p = p;
    es.line = line;
    es.err = 0;
    es.has_sym = 0;
    es.sym_idx = -1;
    int64_t val = expr_parse_add(&es);
    if (es.err) return -1;
    const char *after = skip_ws(es.p);
    if (*after != '\0') {
        add_error2(ctx, line, "unexpected trailing token in operand", after);
        return -1;
    }

    if (es.has_sym) {
        out->kind = OP_SYM;
        out->sym_idx = es.sym_idx;
        out->imm = val;
    } else {
        out->kind = OP_IMM;
        out->imm = val;
    }
    return 0;
}

/* Data directive emitter */

static int emit_data_byte(struct compasm_ctx *ctx, uint8_t b, int line) {
    if (ctx->data_len >= MAX_DATA) {
        add_error(ctx, line, ".data section overflow (max 2048 bytes)");
        return -1;
    }
    ctx->data[ctx->data_len++] = b;
    return 0;
}

static int parse_data_list(struct compasm_ctx *ctx, const char *p, int elem_size, int line) {
    int count = 0;
    while (*p) {
        p = skip_ws(p);
        if (*p == '\0') break;
        if (*p == '"' || (*p == '\'' && elem_size == 1 && p[1] && p[2] != '\'')) {
            char q = *p++;
            while (*p && *p != q) {
                uint8_t ch;
                if (*p == '\\' && p[1]) {
                    p++;
                    char e = *p++;
                    if (e == 'n') ch = '\n';
                    else if (e == 'r') ch = '\r';
                    else if (e == 't') ch = '\t';
                    else if (e == '0') ch = 0;
                    else ch = (uint8_t)e;
                } else {
                    ch = (uint8_t)*p++;
                }
                if (emit_data_byte(ctx, ch, line) != 0) return -1;
                count++;
            }
            if (*p != q) {
                add_error(ctx, line, "unterminated string literal in data directive");
                return -1;
            }
            p++;
        } else {
            /* Extract next comma item */
            const char *start = p;
            int in_q = 0;
            while (*p && (*p != ',' || in_q)) {
                if (*p == '\'' || *p == '"') in_q = !in_q;
                p++;
            }
            char item[96];
            size_t ilen = (size_t)(p - start);
            if (ilen >= sizeof(item)) ilen = sizeof(item) - 1;
            memcpy(item, start, ilen);
            item[ilen] = '\0';

            struct expr_state es;
            es.ctx = ctx;
            es.p = item;
            es.line = line;
            es.err = 0;
            es.has_sym = 0;
            es.sym_idx = -1;
            int64_t val = expr_parse_add(&es);
            if (es.err) return -1;
            if (es.has_sym) {
                add_error(ctx, line, "unresolved symbol in data initializer");
                return -1;
            }
            uint64_t u = (uint64_t)val;
            for (int b = 0; b < elem_size; b++) {
                if (emit_data_byte(ctx, (uint8_t)((u >> (b * 8)) & 0xFF), line) != 0) return -1;
            }
            count++;
        }
        p = skip_ws(p);
        if (*p == ',') {
            p++;
        } else if (*p != '\0') {
            add_error(ctx, line, "expected ',' in data list");
            return -1;
        }
    }
    if (count == 0) {
        add_error(ctx, line, "empty data directive");
        return -1;
    }
    return 0;
}

/* Source line parser */

static void strip_comment(char *line) {
    int in_sq = 0;
    int in_dq = 0;
    for (size_t i = 0; line[i] != '\0'; i++) {
        char c = line[i];
        if ((in_sq || in_dq) && c == '\\' && line[i + 1] != '\0') {
            i++;
            continue;
        }
        if (c == '\'' && !in_dq) {
            in_sq = !in_sq;
        } else if (c == '"' && !in_sq) {
            in_dq = !in_dq;
        } else if (!in_sq && !in_dq) {
            if (c == ';' || c == '#') {
                line[i] = '\0';
                return;
            }
            if (c == '/' && line[i + 1] == '/') {
                line[i] = '\0';
                return;
            }
        }
    }
}

static void trim_trailing(char *s) {
    size_t len = strlen(s);
    while (len > 0 && (s[len - 1] == ' ' || s[len - 1] == '\t' || s[len - 1] == '\r')) {
        s[--len] = '\0';
    }
}

static int define_label(struct compasm_ctx *ctx, const char *name, int line) {
    int idx = get_or_add_sym(ctx, name, line);
    if (idx < 0) return -1;
    if (ctx->syms[idx].defined) {
        add_error2(ctx, line, "duplicate label definition", name);
        return -1;
    }
    ctx->syms[idx].kind = SYM_LABEL;
    ctx->syms[idx].section = ctx->cur_section;
    ctx->syms[idx].defined = 1;
    ctx->syms[idx].line = line;

    if (ctx->cur_section == SEC_DATA) {
        ctx->syms[idx].value = (int64_t)ctx->data_len;
    } else {
        if (ctx->insn_count >= MAX_INSNS) {
            add_error(ctx, line, "program too large (max 320 instructions)");
            return -1;
        }
        struct asm_insn *in = &ctx->insns[ctx->insn_count++];
        memset(in, 0, sizeof(*in));
        in->op = OPK_LABEL;
        in->line = line;
        in->sym_idx = idx;
    }
    return idx;
}

static int is_data_kw(const char *w) {
    return (strcasecmp_local(w, "db") == 0 ||
            strcasecmp_local(w, "dw") == 0 ||
            strcasecmp_local(w, "dd") == 0 ||
            strcasecmp_local(w, "dq") == 0 ||
            strcasecmp_local(w, "resb") == 0 ||
            strcasecmp_local(w, "times") == 0 ||
            strcasecmp_local(w, "equ") == 0);
}

static void parse_line(struct compasm_ctx *ctx, char *raw_line, int line_no) {
    strip_comment(raw_line);
    trim_trailing(raw_line);
    const char *p = skip_ws(raw_line);
    if (*p == '\0') return;

    int restore_sec = -1;

    /* Ignore NASM bits bracket directive */
    if (*p == '[') {
        if (strstr(p, "bits") || strstr(p, "BITS")) {
            return;
        }
    }

    /* Handle %define constant */
    if (strncmp(p, "%define", 7) == 0 && (p[7] == ' ' || p[7] == '\t')) {
        p = skip_ws(p + 7);
        char name[MAX_NAME];
        if (!read_word(&p, name, sizeof(name))) {
            add_error(ctx, line_no, "expected constant name after %define");
            return;
        }
        struct expr_state es = { ctx, skip_ws(p), line_no, 0, 0, -1 };
        int64_t v = expr_parse_add(&es);
        if (es.err || es.has_sym) {
            if (!es.err) add_error(ctx, line_no, "%define requires constant expression");
            return;
        }
        int idx = get_or_add_sym(ctx, name, line_no);
        if (idx >= 0) {
            ctx->syms[idx].kind = SYM_EQU;
            ctx->syms[idx].value = v;
            ctx->syms[idx].defined = 1;
        }
        return;
    }

    /* Parse optional label prefix */
    const char *scan = p;
    char first_word[MAX_NAME];
    if (read_word(&scan, first_word, sizeof(first_word))) {
        const char *after_w = skip_ws(scan);
        if (*after_w == ':') {
            const char *after_col = skip_ws(after_w + 1);
            const char *peek = after_col;
            char next_w[MAX_NAME];
            if (read_word(&peek, next_w, sizeof(next_w)) &&
                is_data_kw(next_w) && strcasecmp_local(next_w, "equ") != 0) {
                restore_sec = ctx->cur_section;
                ctx->cur_section = SEC_DATA;
            }
            if (define_label(ctx, first_word, line_no) < 0) {
                if (restore_sec >= 0) ctx->cur_section = restore_sec;
                return;
            }
            p = after_col;
            if (*p == '\0') {
                if (restore_sec >= 0) ctx->cur_section = restore_sec;
                return;
            }
        } else {
            /* Parse colonless NASM data label */
            const char *scan2 = after_w;
            char second_word[MAX_NAME];
            if (read_word(&scan2, second_word, sizeof(second_word)) && is_data_kw(second_word)) {
                if (strcasecmp_local(second_word, "equ") == 0) {
                    struct expr_state es = { ctx, skip_ws(scan2), line_no, 0, 0, -1 };
                    int64_t v = expr_parse_add(&es);
                    if (es.err || es.has_sym) {
                        if (!es.err) add_error(ctx, line_no, "equ requires a constant expression");
                        return;
                    }
                    int idx = get_or_add_sym(ctx, first_word, line_no);
                    if (idx >= 0) {
                        ctx->syms[idx].kind = SYM_EQU;
                        ctx->syms[idx].value = v;
                        ctx->syms[idx].defined = 1;
                    }
                    return;
                }
                /* Switch temporarily for inline data */
                restore_sec = ctx->cur_section;
                ctx->cur_section = SEC_DATA;
                if (define_label(ctx, first_word, line_no) < 0) {
                    ctx->cur_section = restore_sec;
                    return;
                }
                p = after_w;
            }
        }
    }

    /* Read directive or mnemonic */
    char kw[MAX_NAME];
    if (!read_word(&p, kw, sizeof(kw))) {
        if (restore_sec >= 0) ctx->cur_section = restore_sec;
        add_error(ctx, line_no, "invalid syntax");
        return;
    }
    p = skip_ws(p);

    /* Section and meta directives */
    if (strcasecmp_local(kw, "section") == 0 || strcasecmp_local(kw, "segment") == 0) {
        char sec[MAX_NAME];
        if (!read_word(&p, sec, sizeof(sec))) {
            add_error(ctx, line_no, "expected section name (.text or .data)");
            return;
        }
        if (strcasecmp_local(sec, ".text") == 0 || strcasecmp_local(sec, ".code") == 0 ||
            strcasecmp_local(sec, "text") == 0) {
            ctx->cur_section = SEC_TEXT;
        } else if (strcasecmp_local(sec, ".data") == 0 || strcasecmp_local(sec, ".rodata") == 0 ||
                   strcasecmp_local(sec, ".bss") == 0 || strcasecmp_local(sec, "data") == 0) {
            ctx->cur_section = SEC_DATA;
        } else {
            add_error2(ctx, line_no, "unsupported section", sec);
        }
        return;
    }
    if (strcasecmp_local(kw, ".text") == 0 || strcasecmp_local(kw, ".code") == 0) {
        ctx->cur_section = SEC_TEXT;
        return;
    }
    if (strcasecmp_local(kw, ".data") == 0 || strcasecmp_local(kw, ".rodata") == 0 ||
        strcasecmp_local(kw, ".bss") == 0) {
        ctx->cur_section = SEC_DATA;
        return;
    }
    if (strcasecmp_local(kw, "global") == 0 || strcasecmp_local(kw, ".global") == 0 ||
        strcasecmp_local(kw, ".globl") == 0) {
        char sym[MAX_NAME];
        if (!read_word(&p, sym, sizeof(sym))) {
            add_error(ctx, line_no, "expected symbol name after global");
            return;
        }
        int idx = get_or_add_sym(ctx, sym, line_no);
        if (idx >= 0) {
            ctx->syms[idx].is_global = 1;
            if (ctx->entry_sym < 0 || strcmp(sym, "_start") == 0 || strcmp(sym, "main") == 0) {
                ctx->entry_sym = idx;
            }
        }
        return;
    }
    if (strcasecmp_local(kw, "bits") == 0 || strcasecmp_local(kw, "default") == 0 ||
        strcasecmp_local(kw, "extern") == 0 || strcasecmp_local(kw, ".align") == 0 ||
        strcasecmp_local(kw, "align") == 0) {
        return;
    }

    /* Emit data directives */
    if (strcasecmp_local(kw, "db") == 0) {
        parse_data_list(ctx, p, 1, line_no);
        if (restore_sec >= 0) ctx->cur_section = restore_sec;
        return;
    }
    if (strcasecmp_local(kw, "dw") == 0) {
        parse_data_list(ctx, p, 2, line_no);
        if (restore_sec >= 0) ctx->cur_section = restore_sec;
        return;
    }
    if (strcasecmp_local(kw, "dd") == 0) {
        parse_data_list(ctx, p, 4, line_no);
        if (restore_sec >= 0) ctx->cur_section = restore_sec;
        return;
    }
    if (strcasecmp_local(kw, "dq") == 0) {
        parse_data_list(ctx, p, 8, line_no);
        if (restore_sec >= 0) ctx->cur_section = restore_sec;
        return;
    }
    if (strcasecmp_local(kw, "resb") == 0) {
        struct expr_state es = { ctx, p, line_no, 0, 0, -1 };
        int64_t n = expr_parse_add(&es);
        if (es.err || es.has_sym || n < 0 || n > MAX_DATA) {
            if (!es.err) add_error(ctx, line_no, "invalid byte count in resb");
            if (restore_sec >= 0) ctx->cur_section = restore_sec;
            return;
        }
        for (int64_t i = 0; i < n; i++) {
            if (emit_data_byte(ctx, 0, line_no) != 0) break;
        }
        if (restore_sec >= 0) ctx->cur_section = restore_sec;
        return;
    }
    if (strcasecmp_local(kw, "times") == 0) {
        struct expr_state es = { ctx, p, line_no, 0, 0, -1 };
        int64_t n = expr_parse_add(&es);
        if (es.err || es.has_sym || n < 0 || n > MAX_DATA) {
            if (!es.err) add_error(ctx, line_no, "invalid repeat count in times");
            if (restore_sec >= 0) ctx->cur_section = restore_sec;
            return;
        }
        const char *rest = skip_ws(es.p);
        char dkw[MAX_NAME];
        if (!read_word(&rest, dkw, sizeof(dkw)) || strcasecmp_local(dkw, "db") != 0) {
            add_error(ctx, line_no, "times currently supports 'times N db <val>'");
            if (restore_sec >= 0) ctx->cur_section = restore_sec;
            return;
        }
        struct expr_state ves = { ctx, skip_ws(rest), line_no, 0, 0, -1 };
        int64_t v = expr_parse_add(&ves);
        if (ves.err || ves.has_sym) {
            if (!ves.err) add_error(ctx, line_no, "times db requires constant byte");
            if (restore_sec >= 0) ctx->cur_section = restore_sec;
            return;
        }
        for (int64_t i = 0; i < n; i++) {
            if (emit_data_byte(ctx, (uint8_t)(v & 0xFF), line_no) != 0) break;
        }
        if (restore_sec >= 0) ctx->cur_section = restore_sec;
        return;
    }

    if (restore_sec >= 0) ctx->cur_section = restore_sec;

    /* Lookup instruction mnemonic */
    int op = OPK_NONE, cc = 0;
    if (!lookup_mnem(kw, &op, &cc)) {
        add_error2(ctx, line_no, "unknown instruction", kw);
        return;
    }

    if (ctx->cur_section != SEC_TEXT) {
        /* Switch automatically to .text */
        ctx->cur_section = SEC_TEXT;
    }

    if (ctx->insn_count >= MAX_INSNS) {
        add_error(ctx, line_no, "program too large (max 320 instructions)");
        return;
    }

    struct asm_insn *in = &ctx->insns[ctx->insn_count++];
    memset(in, 0, sizeof(*in));
    in->op = op;
    in->cc = cc;
    in->line = line_no;

    /* Parse comma-separated operands */
    if (*p != '\0') {
        while (*p) {
            if (in->op_count >= 3) {
                add_error(ctx, line_no, "too many operands (max 3)");
                return;
            }
            const char *start = p;
            int depth = 0, in_q = 0;
            while (*p && (*p != ',' || depth > 0 || in_q)) {
                if (in_q && *p == '\\' && p[1] != '\0') {
                    p += 2;
                    continue;
                }
                if (*p == '\'' || *p == '"') in_q = !in_q;
                else if (!in_q && (*p == '[' || *p == '(')) depth++;
                else if (!in_q && (*p == ']' || *p == ')')) depth--;
                p++;
            }
            char op_str[96];
            size_t olen = (size_t)(p - start);
            if (olen >= sizeof(op_str)) olen = sizeof(op_str) - 1;
            memcpy(op_str, start, olen);
            op_str[olen] = '\0';
            trim_trailing(op_str);

            if (parse_operand(ctx, op_str, line_no, &in->ops[in->op_count]) != 0) {
                return;
            }
            in->op_count++;
            if (*p == ',') {
                p = skip_ws(p + 1);
                if (*p == '\0') {
                    add_error(ctx, line_no, "trailing comma with missing operand");
                    return;
                }
            }
        }
    }
}

/* x86_64 instruction encoder */

static int fits_i8(int64_t v)  { return (v >= -128LL && v <= 127LL); }
static int fits_i32(int64_t v) { return (v >= -2147483648LL && v <= 2147483647LL); }
static int fits_u32(int64_t v) { return (v >= 0LL && v <= 0xFFFFFFFFLL); }

struct emit_buf {
    uint8_t *out;       /* NULL for size pass */
    uint32_t pos;
    uint32_t cap;
    int overflow;
};

static void eb_u8(struct emit_buf *eb, uint8_t b) {
    if (eb->out) {
        if (eb->pos < eb->cap) eb->out[eb->pos] = b;
        else eb->overflow = 1;
    }
    eb->pos++;
}

static void eb_u16(struct emit_buf *eb, uint16_t v) {
    eb_u8(eb, (uint8_t)(v & 0xFF));
    eb_u8(eb, (uint8_t)((v >> 8) & 0xFF));
}

static void eb_u32(struct emit_buf *eb, uint32_t v) {
    eb_u8(eb, (uint8_t)(v & 0xFF));
    eb_u8(eb, (uint8_t)((v >> 8) & 0xFF));
    eb_u8(eb, (uint8_t)((v >> 16) & 0xFF));
    eb_u8(eb, (uint8_t)((v >> 24) & 0xFF));
}

static void eb_u64(struct emit_buf *eb, uint64_t v) {
    eb_u32(eb, (uint32_t)(v & 0xFFFFFFFFULL));
    eb_u32(eb, (uint32_t)((v >> 32) & 0xFFFFFFFFULL));
}

static void add_reloc(struct compasm_ctx *ctx, uint32_t patch_off, uint32_t next_ip,
                      int sym_idx, int kind, int64_t addend, int line) {
    if (ctx->reloc_count >= MAX_RELOCS) {
        add_error(ctx, line, "relocation table overflow");
        return;
    }
    struct asm_reloc *r = &ctx->relocs[ctx->reloc_count++];
    r->offset = patch_off;
    r->next_ip = next_ip;
    r->sym_idx = sym_idx;
    r->kind = kind;
    r->addend = addend;
    r->line = line;
}

static int emit_rex_if_needed(struct compasm_ctx *ctx, struct emit_buf *eb, int line,
                              int w, int r_reg, int x_reg, int b_reg,
                              int force_rex, int has_high8) {
    uint8_t rex = 0x40;
    if (w) rex |= 0x08;
    if (r_reg >= 8) rex |= 0x04;
    if (x_reg >= 8) rex |= 0x02;
    if (b_reg >= 8) rex |= 0x01;
    if (rex != 0x40 || force_rex) {
        if (has_high8) {
            add_error(ctx, line, "cannot use ah/ch/dh/bh with REX prefix or r8..r15");
            return -1;
        }
        eb_u8(eb, rex);
    }
    return 0;
}

static int needs_byte_rex(const struct asm_operand *op) {
    return (op->kind == OP_REG && op->reg_size == 1 && !op->is_high8 &&
            op->reg >= 4 && op->reg <= 7);
}

static int emit_modrm_rm(struct compasm_ctx *ctx, struct emit_buf *eb, int line,
                         int reg_field, const struct asm_operand *rm,
                         uint32_t *out_rip_patch_off) {
    if (out_rip_patch_off) *out_rip_patch_off = 0xFFFFFFFFU;

    if (rm->kind == OP_REG) {
        eb_u8(eb, (uint8_t)(0xC0 | ((reg_field & 7) << 3) | (rm->reg & 7)));
        return 0;
    }
    if (rm->kind != OP_MEM) {
        add_error(ctx, line, "internal error: expected reg or memory operand");
        return -1;
    }

    /* RIP-relative operand */
    if (rm->is_rip_rel) {
        eb_u8(eb, (uint8_t)(((reg_field & 7) << 3) | 5));
        if (out_rip_patch_off) *out_rip_patch_off = eb->pos;
        eb_u32(eb, 0);
        return 0;
    }

    /* Absolute 32-bit address */
    if (!rm->has_base && !rm->has_index) {
        eb_u8(eb, (uint8_t)(((reg_field & 7) << 3) | 4));
        eb_u8(eb, 0x25); /* SIB for absolute disp32 */
        eb_u32(eb, (uint32_t)(int32_t)rm->imm);
        return 0;
    }

    /* SIB addressing with index */
    if (rm->has_index) {
        uint8_t sc = 0;
        if (rm->scale == 2) sc = 1;
        else if (rm->scale == 4) sc = 2;
        else if (rm->scale == 8) sc = 3;

        if (!rm->has_base) {
            eb_u8(eb, (uint8_t)(((reg_field & 7) << 3) | 4));
            eb_u8(eb, (uint8_t)((sc << 6) | ((rm->index_reg & 7) << 3) | 5));
            eb_u32(eb, (uint32_t)(int32_t)rm->imm);
            return 0;
        }
        int b7 = rm->base_reg & 7;
        uint8_t mod;
        if (rm->imm == 0 && b7 != 5) mod = 0;
        else if (fits_i8(rm->imm)) mod = 1;
        else mod = 2;

        eb_u8(eb, (uint8_t)((mod << 6) | ((reg_field & 7) << 3) | 4));
        eb_u8(eb, (uint8_t)((sc << 6) | ((rm->index_reg & 7) << 3) | b7));
        if (mod == 1) eb_u8(eb, (uint8_t)(int8_t)rm->imm);
        else if (mod == 2) eb_u32(eb, (uint32_t)(int32_t)rm->imm);
        return 0;
    }

    /* Base register only */
    int b7 = rm->base_reg & 7;
    uint8_t mod;
    if (rm->imm == 0 && b7 != 5) mod = 0;
    else if (fits_i8(rm->imm)) mod = 1;
    else mod = 2;

    eb_u8(eb, (uint8_t)((mod << 6) | ((reg_field & 7) << 3) | b7));
    if (b7 == 4) {
        eb_u8(eb, 0x24); /* SIB for rsp/r12 base */
    }
    if (mod == 1) eb_u8(eb, (uint8_t)(int8_t)rm->imm);
    else if (mod == 2) eb_u32(eb, (uint32_t)(int32_t)rm->imm);
    return 0;
}

static int rm_base_for_rex(const struct asm_operand *rm) {
    if (rm->kind == OP_REG) return rm->reg;
    if (rm->kind == OP_MEM && rm->has_base) return rm->base_reg;
    return 0;
}

static int rm_index_for_rex(const struct asm_operand *rm) {
    if (rm->kind == OP_MEM && rm->has_index) return rm->index_reg;
    return 0;
}

static int encode_insn(struct compasm_ctx *ctx, struct asm_insn *in,
                       struct emit_buf *eb, int record_relocs) {
    int line = in->line;
    uint32_t start_pos = eb->pos;
    uint32_t rip_patch = 0xFFFFFFFFU;
    int rip_sym = -1;
    int64_t rip_add = 0;

    if (in->op == OPK_LABEL || in->deleted) {
        return 0;
    }

    /* Zero-operand instructions */
    switch (in->op) {
        case OPK_NOP:
            if (in->op_count != 0) { add_error(ctx, line, "nop takes no operands"); return -1; }
            eb_u8(eb, 0x90); return 0;
        case OPK_RDTSC:
            if (in->op_count != 0) { add_error(ctx, line, "rdtsc takes no operands"); return -1; }
            eb_u8(eb, 0x0F); eb_u8(eb, 0x31); return 0;
        case OPK_CPUID:
            if (in->op_count != 0) { add_error(ctx, line, "cpuid takes no operands"); return -1; }
            eb_u8(eb, 0x0F); eb_u8(eb, 0xA2); return 0;
        case OPK_SYSCALL:
            /* Map syscall to int 0x80 */
            if (in->op_count != 0) { add_error(ctx, line, "syscall takes no operands"); return -1; }
            eb_u8(eb, 0xCD); eb_u8(eb, 0x80); return 0;
        case OPK_CBW:  eb_u8(eb, 0x66); eb_u8(eb, 0x98); return 0;
        case OPK_CWDE: eb_u8(eb, 0x98); return 0;
        case OPK_CDQE: eb_u8(eb, 0x48); eb_u8(eb, 0x98); return 0;
        case OPK_CQO:  eb_u8(eb, 0x48); eb_u8(eb, 0x99); return 0;
        case OPK_CLC:  eb_u8(eb, 0xF8); return 0;
        case OPK_STC:  eb_u8(eb, 0xF9); return 0;
        case OPK_CLD:  eb_u8(eb, 0xFC); return 0;
        case OPK_STD:  eb_u8(eb, 0xFD); return 0;
        case OPK_PAUSE: eb_u8(eb, 0xF3); eb_u8(eb, 0x90); return 0;
        case OPK_RET:
            if (in->op_count == 0) { eb_u8(eb, 0xC3); return 0; }
            if (in->op_count == 1 && in->ops[0].kind == OP_IMM) {
                eb_u8(eb, 0xC2); eb_u16(eb, (uint16_t)in->ops[0].imm); return 0;
            }
            add_error(ctx, line, "invalid operand for ret"); return -1;
        case OPK_INT:
            if (in->op_count != 1 || in->ops[0].kind != OP_IMM) {
                add_error(ctx, line, "int requires an immediate vector (e.g. int 0x80)");
                return -1;
            }
            eb_u8(eb, 0xCD); eb_u8(eb, (uint8_t)(in->ops[0].imm & 0xFF)); return 0;
        default:
            break;
    }

    /* Branch and call instructions */
    if (in->op == OPK_JMP || in->op == OPK_JCC || in->op == OPK_CALL || in->op == OPK_LOOP) {
        if (in->op_count != 1) {
            add_error(ctx, line, "branch instruction requires exactly 1 target operand");
            return -1;
        }
        struct asm_operand *t = &in->ops[0];
        if ((in->op == OPK_JMP || in->op == OPK_CALL) && t->kind == OP_REG) {
            if (t->reg_size != 8) {
                add_error(ctx, line, "indirect jmp/call requires 64-bit register");
                return -1;
            }
            if (t->reg >= 8) eb_u8(eb, 0x41);
            eb_u8(eb, 0xFF);
            eb_u8(eb, (uint8_t)(0xC0 | ((in->op == OPK_JMP ? 4 : 2) << 3) | (t->reg & 7)));
            return 0;
        }
        if (t->kind != OP_SYM) {
            add_error(ctx, line, "branch target must be a label");
            return -1;
        }
        if (in->op == OPK_LOOP) {
            eb_u8(eb, 0xE2);
            uint32_t patch = eb->pos;
            eb_u8(eb, 0);
            if (record_relocs) add_reloc(ctx, patch, eb->pos, t->sym_idx, RELOC_REL8_TEXT, t->imm, line);
            return 0;
        }
        if (in->op == OPK_CALL) {
            eb_u8(eb, 0xE8);
            uint32_t patch = eb->pos;
            eb_u32(eb, 0);
            if (record_relocs) add_reloc(ctx, patch, eb->pos, t->sym_idx, RELOC_REL32_TEXT, t->imm, line);
            return 0;
        }
        if (in->op == OPK_JMP) {
            if (in->is_short) {
                eb_u8(eb, 0xEB);
                uint32_t patch = eb->pos;
                eb_u8(eb, 0);
                if (record_relocs) add_reloc(ctx, patch, eb->pos, t->sym_idx, RELOC_REL8_TEXT, t->imm, line);
            } else {
                eb_u8(eb, 0xE9);
                uint32_t patch = eb->pos;
                eb_u32(eb, 0);
                if (record_relocs) add_reloc(ctx, patch, eb->pos, t->sym_idx, RELOC_REL32_TEXT, t->imm, line);
            }
            return 0;
        }
        /* OPK_JCC */
        if (in->is_short) {
            eb_u8(eb, (uint8_t)(0x70 + (in->cc & 0xF)));
            uint32_t patch = eb->pos;
            eb_u8(eb, 0);
            if (record_relocs) add_reloc(ctx, patch, eb->pos, t->sym_idx, RELOC_REL8_TEXT, t->imm, line);
        } else {
            eb_u8(eb, 0x0F);
            eb_u8(eb, (uint8_t)(0x80 + (in->cc & 0xF)));
            uint32_t patch = eb->pos;
            eb_u32(eb, 0);
            if (record_relocs) add_reloc(ctx, patch, eb->pos, t->sym_idx, RELOC_REL32_TEXT, t->imm, line);
        }
        return 0;
    }

    /* Stack push and pop */
    if (in->op == OPK_PUSH || in->op == OPK_POP) {
        if (in->op_count != 1) {
            add_error(ctx, line, "push/pop requires 1 operand");
            return -1;
        }
        struct asm_operand *o = &in->ops[0];
        if (o->kind == OP_REG) {
            if (o->reg_size != 8 && o->reg_size != 2) {
                add_error(ctx, line, "push/pop supports 64-bit (or 16-bit) registers");
                return -1;
            }
            if (o->reg_size == 2) eb_u8(eb, 0x66);
            if (o->reg >= 8) eb_u8(eb, 0x41);
            eb_u8(eb, (uint8_t)((in->op == OPK_PUSH ? 0x50 : 0x58) + (o->reg & 7)));
            return 0;
        }
        if (in->op == OPK_PUSH && o->kind == OP_IMM) {
            if (fits_i8(o->imm)) {
                eb_u8(eb, 0x6A);
                eb_u8(eb, (uint8_t)(int8_t)o->imm);
            } else if (fits_i32(o->imm)) {
                eb_u8(eb, 0x68);
                eb_u32(eb, (uint32_t)(int32_t)o->imm);
            } else {
                add_error(ctx, line, "push immediate exceeds 32-bit range");
                return -1;
            }
            return 0;
        }
        if (o->kind == OP_MEM) {
            if (emit_rex_if_needed(ctx, eb, line, 0, 0, rm_index_for_rex(o), rm_base_for_rex(o), 0, 0) != 0) return -1;
            eb_u8(eb, (in->op == OPK_PUSH) ? 0xFF : 0x8F);
            if (emit_modrm_rm(ctx, eb, line, (in->op == OPK_PUSH) ? 6 : 0, o, &rip_patch) != 0) return -1;
            if (record_relocs && o->is_rip_rel && o->sym_idx >= 0) {
                add_reloc(ctx, rip_patch, eb->pos, o->sym_idx, RELOC_RIP32_ANY, o->imm, line);
            }
            return 0;
        }
        add_error(ctx, line, "invalid operand for push/pop");
        return -1;
    }

    /* Unary arithmetic instructions */
    if (in->op == OPK_INC || in->op == OPK_DEC || in->op == OPK_NEG || in->op == OPK_NOT ||
        in->op == OPK_MUL || in->op == OPK_DIV || in->op == OPK_IDIV ||
        (in->op == OPK_IMUL && in->op_count == 1)) {
        if (in->op_count != 1) {
            add_error(ctx, line, "unary arithmetic instruction requires 1 operand");
            return -1;
        }
        struct asm_operand *o = &in->ops[0];
        if (o->kind != OP_REG && o->kind != OP_MEM) {
            add_error(ctx, line, "operand must be a register or memory");
            return -1;
        }
        int sz = (o->kind == OP_REG) ? o->reg_size : (o->mem_size ? o->mem_size : 8);
        if (sz == 2) eb_u8(eb, 0x66);
        int w = (sz == 8);
        if (emit_rex_if_needed(ctx, eb, line, w, 0, rm_index_for_rex(o), rm_base_for_rex(o),
                               needs_byte_rex(o), o->is_high8) != 0) return -1;
        uint8_t opc = 0xF7;
        int ext = 0;
        if (in->op == OPK_INC) { opc = (sz == 1) ? 0xFE : 0xFF; ext = 0; }
        else if (in->op == OPK_DEC) { opc = (sz == 1) ? 0xFE : 0xFF; ext = 1; }
        else if (in->op == OPK_NOT) { opc = (sz == 1) ? 0xF6 : 0xF7; ext = 2; }
        else if (in->op == OPK_NEG) { opc = (sz == 1) ? 0xF6 : 0xF7; ext = 3; }
        else if (in->op == OPK_MUL) { opc = (sz == 1) ? 0xF6 : 0xF7; ext = 4; }
        else if (in->op == OPK_IMUL) { opc = (sz == 1) ? 0xF6 : 0xF7; ext = 5; }
        else if (in->op == OPK_DIV) { opc = (sz == 1) ? 0xF6 : 0xF7; ext = 6; }
        else if (in->op == OPK_IDIV) { opc = (sz == 1) ? 0xF6 : 0xF7; ext = 7; }
        eb_u8(eb, opc);
        if (emit_modrm_rm(ctx, eb, line, ext, o, &rip_patch) != 0) return -1;
        if (record_relocs && o->kind == OP_MEM && o->is_rip_rel && o->sym_idx >= 0) {
            add_reloc(ctx, rip_patch, eb->pos, o->sym_idx, RELOC_RIP32_ANY, o->imm, line);
        }
        return 0;
    }

    /* Multi-operand imul instruction */
    if (in->op == OPK_IMUL) {
        if (in->op_count < 2 || in->ops[0].kind != OP_REG) {
            add_error(ctx, line, "imul destination must be a register");
            return -1;
        }
        struct asm_operand *dst = &in->ops[0];
        int sz = dst->reg_size;
        if (sz == 1) { add_error(ctx, line, "2/3-op imul does not support 8-bit registers"); return -1; }
        if (sz == 2) eb_u8(eb, 0x66);
        int w = (sz == 8);
        if (in->op_count == 2 && in->ops[1].kind == OP_IMM) {
            /* Encode imul reg, imm */
            int64_t imm = in->ops[1].imm;
            if (sz == 8 && !fits_i32(imm)) {
                add_error(ctx, line, "imul immediate exceeds 32-bit range");
                return -1;
            }
            if (emit_rex_if_needed(ctx, eb, line, w, dst->reg, 0, dst->reg, 0, 0) != 0) return -1;
            if (fits_i8(imm)) {
                eb_u8(eb, 0x6B);
                emit_modrm_rm(ctx, eb, line, dst->reg, dst, NULL);
                eb_u8(eb, (uint8_t)(int8_t)imm);
            } else {
                eb_u8(eb, 0x69);
                emit_modrm_rm(ctx, eb, line, dst->reg, dst, NULL);
                if (sz == 2) eb_u16(eb, (uint16_t)imm);
                else eb_u32(eb, (uint32_t)(int32_t)imm);
            }
            return 0;
        }
        if (in->op_count == 2 && (in->ops[1].kind == OP_REG || in->ops[1].kind == OP_MEM)) {
            struct asm_operand *src = &in->ops[1];
            if (src->kind == OP_REG && src->reg_size != sz) {
                add_error(ctx, line, "imul operand size mismatch");
                return -1;
            }
            if (src->kind == OP_MEM && src->mem_size && src->mem_size != sz) {
                add_error(ctx, line, "imul memory size mismatch");
                return -1;
            }
            if (emit_rex_if_needed(ctx, eb, line, w, dst->reg, rm_index_for_rex(src), rm_base_for_rex(src), 0, 0) != 0) return -1;
            eb_u8(eb, 0x0F); eb_u8(eb, 0xAF);
            if (emit_modrm_rm(ctx, eb, line, dst->reg, src, &rip_patch) != 0) return -1;
            if (record_relocs && src->kind == OP_MEM && src->is_rip_rel && src->sym_idx >= 0) {
                add_reloc(ctx, rip_patch, eb->pos, src->sym_idx, RELOC_RIP32_ANY, src->imm, line);
            }
            return 0;
        }
        if (in->op_count == 3 && (in->ops[1].kind == OP_REG || in->ops[1].kind == OP_MEM) && in->ops[2].kind == OP_IMM) {
            struct asm_operand *src = &in->ops[1];
            int64_t imm = in->ops[2].imm;
            if (src->kind == OP_REG && src->reg_size != sz) {
                add_error(ctx, line, "imul operand size mismatch");
                return -1;
            }
            if (src->kind == OP_MEM && src->mem_size && src->mem_size != sz) {
                add_error(ctx, line, "imul memory size mismatch");
                return -1;
            }
            if (sz == 8 && !fits_i32(imm)) {
                add_error(ctx, line, "imul immediate exceeds 32-bit range");
                return -1;
            }
            if (emit_rex_if_needed(ctx, eb, line, w, dst->reg, rm_index_for_rex(src), rm_base_for_rex(src), 0, 0) != 0) return -1;
            if (fits_i8(imm)) {
                eb_u8(eb, 0x6B);
                if (emit_modrm_rm(ctx, eb, line, dst->reg, src, &rip_patch) != 0) return -1;
                eb_u8(eb, (uint8_t)(int8_t)imm);
            } else {
                eb_u8(eb, 0x69);
                if (emit_modrm_rm(ctx, eb, line, dst->reg, src, &rip_patch) != 0) return -1;
                if (sz == 2) eb_u16(eb, (uint16_t)imm);
                else eb_u32(eb, (uint32_t)(int32_t)imm);
            }
            if (record_relocs && src->kind == OP_MEM && src->is_rip_rel && src->sym_idx >= 0) {
                add_reloc(ctx, rip_patch, eb->pos, src->sym_idx, RELOC_RIP32_ANY, src->imm, line);
            }
            return 0;
        }
        add_error(ctx, line, "invalid operands for imul");
        return -1;
    }

    /* Two-operand instructions */
    if (in->op_count != 2) {
        add_error(ctx, line, "instruction requires exactly 2 operands");
        return -1;
    }
    struct asm_operand *dst = &in->ops[0];
    struct asm_operand *src = &in->ops[1];

    /* Load effective address */
    if (in->op == OPK_LEA) {
        if (dst->kind != OP_REG || (src->kind != OP_MEM && src->kind != OP_SYM)) {
            add_error(ctx, line, "lea requires (reg, [mem])");
            return -1;
        }
        if (dst->reg_size != 8 && dst->reg_size != 4) {
            add_error(ctx, line, "lea requires 32-bit or 64-bit register");
            return -1;
        }
        struct asm_operand m = *src;
        if (src->kind == OP_SYM) {
            memset(&m, 0, sizeof(m));
            m.kind = OP_MEM;
            m.is_rip_rel = 1;
            m.sym_idx = src->sym_idx;
            m.imm = src->imm;
        }
        int w = (dst->reg_size == 8);
        if (emit_rex_if_needed(ctx, eb, line, w, dst->reg, rm_index_for_rex(&m), rm_base_for_rex(&m), 0, 0) != 0) return -1;
        eb_u8(eb, 0x8D);
        if (emit_modrm_rm(ctx, eb, line, dst->reg, &m, &rip_patch) != 0) return -1;
        if (record_relocs && m.is_rip_rel && m.sym_idx >= 0) {
            add_reloc(ctx, rip_patch, eb->pos, m.sym_idx, RELOC_RIP32_ANY, m.imm, line);
        }
        return 0;
    }

    /* Move instruction */
    if (in->op == OPK_MOV) {
        /* Encode PIC symbol address load */
        if (dst->kind == OP_REG && src->kind == OP_SYM) {
            if (dst->reg_size != 8) {
                add_error(ctx, line, "loading symbol address requires 64-bit register");
                return -1;
            }
            struct asm_operand m;
            memset(&m, 0, sizeof(m));
            m.kind = OP_MEM;
            m.is_rip_rel = 1;
            m.sym_idx = src->sym_idx;
            m.imm = src->imm;
            if (emit_rex_if_needed(ctx, eb, line, 1, dst->reg, 0, 0, 0, 0) != 0) return -1;
            eb_u8(eb, 0x8D);
            if (emit_modrm_rm(ctx, eb, line, dst->reg, &m, &rip_patch) != 0) return -1;
            if (record_relocs) {
                add_reloc(ctx, rip_patch, eb->pos, m.sym_idx, RELOC_RIP32_ANY, m.imm, line);
            }
            return 0;
        }
        /* mov reg, imm */
        if (dst->kind == OP_REG && src->kind == OP_IMM) {
            int sz = dst->reg_size;
            int64_t imm = src->imm;
            if (sz == 1) {
                if (emit_rex_if_needed(ctx, eb, line, 0, 0, 0, dst->reg, needs_byte_rex(dst), dst->is_high8) != 0) return -1;
                eb_u8(eb, (uint8_t)(0xB0 + (dst->reg & 7)));
                eb_u8(eb, (uint8_t)(imm & 0xFF));
                return 0;
            }
            if (sz == 2) {
                eb_u8(eb, 0x66);
                if (emit_rex_if_needed(ctx, eb, line, 0, 0, 0, dst->reg, 0, 0) != 0) return -1;
                eb_u8(eb, (uint8_t)(0xB8 + (dst->reg & 7)));
                eb_u16(eb, (uint16_t)(imm & 0xFFFF));
                return 0;
            }
            if (sz == 4) {
                if (emit_rex_if_needed(ctx, eb, line, 0, 0, 0, dst->reg, 0, 0) != 0) return -1;
                eb_u8(eb, (uint8_t)(0xB8 + (dst->reg & 7)));
                eb_u32(eb, (uint32_t)(imm & 0xFFFFFFFFULL));
                return 0;
            }
            /* 64-bit register immediate forms */
            if (ctx->opt_level >= 1 && fits_u32(imm)) {
                /* Use zero-extending 32-bit mov */
                if (emit_rex_if_needed(ctx, eb, line, 0, 0, 0, dst->reg, 0, 0) != 0) return -1;
                eb_u8(eb, (uint8_t)(0xB8 + (dst->reg & 7)));
                eb_u32(eb, (uint32_t)imm);
                return 0;
            }
            if (ctx->opt_level >= 1 && fits_i32(imm)) {
                /* Use sign-extended 32-bit mov */
                if (emit_rex_if_needed(ctx, eb, line, 1, 0, 0, dst->reg, 0, 0) != 0) return -1;
                eb_u8(eb, 0xC7);
                eb_u8(eb, (uint8_t)(0xC0 | (dst->reg & 7)));
                eb_u32(eb, (uint32_t)(int32_t)imm);
                return 0;
            }
            /* Emit 64-bit movabs immediate */
            if (emit_rex_if_needed(ctx, eb, line, 1, 0, 0, dst->reg, 0, 0) != 0) return -1;
            eb_u8(eb, (uint8_t)(0xB8 + (dst->reg & 7)));
            eb_u64(eb, (uint64_t)imm);
            return 0;
        }
        /* mov reg, reg */
        if (dst->kind == OP_REG && src->kind == OP_REG) {
            if (dst->reg_size != src->reg_size) {
                add_error(ctx, line, "mov operand size mismatch (use movzx/movsx)");
                return -1;
            }
            int sz = dst->reg_size;
            if (sz == 2) eb_u8(eb, 0x66);
            if (emit_rex_if_needed(ctx, eb, line, (sz == 8), src->reg, 0, dst->reg,
                                   needs_byte_rex(dst) || needs_byte_rex(src),
                                   dst->is_high8 || src->is_high8) != 0) return -1;
            eb_u8(eb, (sz == 1) ? 0x88 : 0x89);
            emit_modrm_rm(ctx, eb, line, src->reg, dst, NULL);
            return 0;
        }
        /* mov reg, mem */
        if (dst->kind == OP_REG && src->kind == OP_MEM) {
            int sz = dst->reg_size;
            if (src->mem_size && src->mem_size != sz) {
                add_error(ctx, line, "mov memory size mismatch with register");
                return -1;
            }
            if (sz == 2) eb_u8(eb, 0x66);
            if (emit_rex_if_needed(ctx, eb, line, (sz == 8), dst->reg,
                                   rm_index_for_rex(src), rm_base_for_rex(src),
                                   needs_byte_rex(dst), dst->is_high8) != 0) return -1;
            eb_u8(eb, (sz == 1) ? 0x8A : 0x8B);
            if (emit_modrm_rm(ctx, eb, line, dst->reg, src, &rip_patch) != 0) return -1;
            if (record_relocs && src->is_rip_rel && src->sym_idx >= 0) {
                add_reloc(ctx, rip_patch, eb->pos, src->sym_idx, RELOC_RIP32_ANY, src->imm, line);
            }
            return 0;
        }
        /* mov mem, reg */
        if (dst->kind == OP_MEM && src->kind == OP_REG) {
            int sz = src->reg_size;
            if (dst->mem_size && dst->mem_size != sz) {
                add_error(ctx, line, "mov memory size mismatch with register");
                return -1;
            }
            if (sz == 2) eb_u8(eb, 0x66);
            if (emit_rex_if_needed(ctx, eb, line, (sz == 8), src->reg,
                                   rm_index_for_rex(dst), rm_base_for_rex(dst),
                                   needs_byte_rex(src), src->is_high8) != 0) return -1;
            eb_u8(eb, (sz == 1) ? 0x88 : 0x89);
            if (emit_modrm_rm(ctx, eb, line, src->reg, dst, &rip_patch) != 0) return -1;
            if (record_relocs && dst->is_rip_rel && dst->sym_idx >= 0) {
                add_reloc(ctx, rip_patch, eb->pos, dst->sym_idx, RELOC_RIP32_ANY, dst->imm, line);
            }
            return 0;
        }
        /* Store immediate to memory */
        if (dst->kind == OP_MEM && src->kind == OP_IMM) {
            int sz = dst->mem_size ? dst->mem_size : 8;
            if (sz == 8 && !fits_i32(src->imm)) {
                add_error(ctx, line, "mov mem immediate exceeds 32-bit range");
                return -1;
            }
            if (sz == 2) eb_u8(eb, 0x66);
            if (emit_rex_if_needed(ctx, eb, line, (sz == 8), 0,
                                   rm_index_for_rex(dst), rm_base_for_rex(dst), 0, 0) != 0) return -1;
            eb_u8(eb, (sz == 1) ? 0xC6 : 0xC7);
            if (emit_modrm_rm(ctx, eb, line, 0, dst, &rip_patch) != 0) return -1;
            if (sz == 1) eb_u8(eb, (uint8_t)src->imm);
            else if (sz == 2) eb_u16(eb, (uint16_t)src->imm);
            else eb_u32(eb, (uint32_t)(int32_t)src->imm);
            if (record_relocs && dst->is_rip_rel && dst->sym_idx >= 0) {
                add_reloc(ctx, rip_patch, eb->pos, dst->sym_idx, RELOC_RIP32_ANY, dst->imm, line);
            }
            return 0;
        }
        add_error(ctx, line, "unsupported operand combination for mov");
        return -1;
    }

    /* MOVZX / MOVSX / MOVSXD */
    if (in->op == OPK_MOVZX || in->op == OPK_MOVSX || in->op == OPK_MOVSXD) {
        if (dst->kind != OP_REG || (src->kind != OP_REG && src->kind != OP_MEM)) {
            add_error(ctx, line, "movzx/movsx requires (reg, reg/mem)");
            return -1;
        }
        int ssz = (src->kind == OP_REG) ? src->reg_size : (src->mem_size ? src->mem_size : 1);
        int dsz = dst->reg_size;
        if (in->op == OPK_MOVSXD || (in->op == OPK_MOVSX && ssz == 4 && dsz == 8)) {
            if (emit_rex_if_needed(ctx, eb, line, 1, dst->reg, rm_index_for_rex(src), rm_base_for_rex(src), 0, 0) != 0) return -1;
            eb_u8(eb, 0x63);
        } else {
            if (ssz != 1 && ssz != 2) {
                add_error(ctx, line, "movzx/movsx source must be 8-bit or 16-bit");
                return -1;
            }
            if (dsz == 2) eb_u8(eb, 0x66);
            if (emit_rex_if_needed(ctx, eb, line, (dsz == 8), dst->reg, rm_index_for_rex(src), rm_base_for_rex(src),
                                   needs_byte_rex(src), src->is_high8) != 0) return -1;
            eb_u8(eb, 0x0F);
            if (in->op == OPK_MOVZX) eb_u8(eb, (ssz == 1) ? 0xB6 : 0xB7);
            else eb_u8(eb, (ssz == 1) ? 0xBE : 0xBF);
        }
        if (emit_modrm_rm(ctx, eb, line, dst->reg, src, &rip_patch) != 0) return -1;
        if (record_relocs && src->kind == OP_MEM && src->is_rip_rel && src->sym_idx >= 0) {
            add_reloc(ctx, rip_patch, eb->pos, src->sym_idx, RELOC_RIP32_ANY, src->imm, line);
        }
        return 0;
    }

    /* XCHG */
    if (in->op == OPK_XCHG) {
        if (dst->kind == OP_REG && src->kind == OP_REG) {
            if (dst->reg_size != src->reg_size) {
                add_error(ctx, line, "xchg operand size mismatch");
                return -1;
            }
            int sz = dst->reg_size;
            if (sz == 2) eb_u8(eb, 0x66);
            if (emit_rex_if_needed(ctx, eb, line, (sz == 8), src->reg, 0, dst->reg,
                                   needs_byte_rex(dst) || needs_byte_rex(src),
                                   dst->is_high8 || src->is_high8) != 0) return -1;
            eb_u8(eb, (sz == 1) ? 0x86 : 0x87);
            emit_modrm_rm(ctx, eb, line, src->reg, dst, NULL);
            return 0;
        }
        add_error(ctx, line, "xchg requires two registers");
        return -1;
    }

    /* Shifts & Rotates */
    if (in->op == OPK_ROL || in->op == OPK_ROR || in->op == OPK_SHL || in->op == OPK_SHR || in->op == OPK_SAR) {
        if (dst->kind != OP_REG && dst->kind != OP_MEM) {
            add_error(ctx, line, "shift destination must be register or memory");
            return -1;
        }
        int ext = 4;
        if (in->op == OPK_ROL) ext = 0;
        else if (in->op == OPK_ROR) ext = 1;
        else if (in->op == OPK_SHL) ext = 4;
        else if (in->op == OPK_SHR) ext = 5;
        else if (in->op == OPK_SAR) ext = 7;

        int sz = (dst->kind == OP_REG) ? dst->reg_size : (dst->mem_size ? dst->mem_size : 8);
        if (sz == 2) eb_u8(eb, 0x66);
        if (emit_rex_if_needed(ctx, eb, line, (sz == 8), 0, rm_index_for_rex(dst), rm_base_for_rex(dst),
                               needs_byte_rex(dst), dst->is_high8) != 0) return -1;

        if (src->kind == OP_REG && src->reg == 1 && src->reg_size == 1 && !src->is_high8) {
            eb_u8(eb, (sz == 1) ? 0xD2 : 0xD3);
            if (emit_modrm_rm(ctx, eb, line, ext, dst, &rip_patch) != 0) return -1;
        } else if (src->kind == OP_IMM) {
            if (src->imm == 1 && ctx->opt_level >= 1) {
                eb_u8(eb, (sz == 1) ? 0xD0 : 0xD1);
                if (emit_modrm_rm(ctx, eb, line, ext, dst, &rip_patch) != 0) return -1;
            } else {
                eb_u8(eb, (sz == 1) ? 0xC0 : 0xC1);
                if (emit_modrm_rm(ctx, eb, line, ext, dst, &rip_patch) != 0) return -1;
                eb_u8(eb, (uint8_t)(src->imm & 0xFF));
            }
        } else {
            add_error(ctx, line, "shift count must be immediate or cl");
            return -1;
        }
        if (record_relocs && dst->kind == OP_MEM && dst->is_rip_rel && dst->sym_idx >= 0) {
            add_reloc(ctx, rip_patch, eb->pos, dst->sym_idx, RELOC_RIP32_ANY, dst->imm, line);
        }
        return 0;
    }

    /* TEST */
    if (in->op == OPK_TEST) {
        if ((dst->kind == OP_REG || dst->kind == OP_MEM) && src->kind == OP_REG) {
            int sz = src->reg_size;
            if (dst->kind == OP_REG && dst->reg_size != sz) {
                add_error(ctx, line, "test operand size mismatch");
                return -1;
            }
            if (sz == 2) eb_u8(eb, 0x66);
            if (emit_rex_if_needed(ctx, eb, line, (sz == 8), src->reg, rm_index_for_rex(dst), rm_base_for_rex(dst),
                                   needs_byte_rex(dst) || needs_byte_rex(src),
                                   dst->is_high8 || src->is_high8) != 0) return -1;
            eb_u8(eb, (sz == 1) ? 0x84 : 0x85);
            if (emit_modrm_rm(ctx, eb, line, src->reg, dst, &rip_patch) != 0) return -1;
            if (record_relocs && dst->kind == OP_MEM && dst->is_rip_rel && dst->sym_idx >= 0) {
                add_reloc(ctx, rip_patch, eb->pos, dst->sym_idx, RELOC_RIP32_ANY, dst->imm, line);
            }
            return 0;
        }
        if ((dst->kind == OP_REG || dst->kind == OP_MEM) && src->kind == OP_IMM) {
            int sz = (dst->kind == OP_REG) ? dst->reg_size : (dst->mem_size ? dst->mem_size : 8);
            if (sz == 8 && !fits_i32(src->imm)) {
                add_error(ctx, line, "test immediate exceeds 32-bit range");
                return -1;
            }
            if (sz == 2) eb_u8(eb, 0x66);
            if (emit_rex_if_needed(ctx, eb, line, (sz == 8), 0, rm_index_for_rex(dst), rm_base_for_rex(dst),
                                   needs_byte_rex(dst), dst->is_high8) != 0) return -1;
            eb_u8(eb, (sz == 1) ? 0xF6 : 0xF7);
            if (emit_modrm_rm(ctx, eb, line, 0, dst, &rip_patch) != 0) return -1;
            if (sz == 1) eb_u8(eb, (uint8_t)src->imm);
            else if (sz == 2) eb_u16(eb, (uint16_t)src->imm);
            else eb_u32(eb, (uint32_t)(int32_t)src->imm);
            if (record_relocs && dst->kind == OP_MEM && dst->is_rip_rel && dst->sym_idx >= 0) {
                add_reloc(ctx, rip_patch, eb->pos, dst->sym_idx, RELOC_RIP32_ANY, dst->imm, line);
            }
            return 0;
        }
        add_error(ctx, line, "invalid operands for test");
        return -1;
    }

    /* Core binary ALU group */
    if (in->op >= OPK_ADD && in->op <= OPK_CMP) {
        int ext = in->op - OPK_ADD;
        /* ALU r/m, reg */
        if ((dst->kind == OP_REG || dst->kind == OP_MEM) && src->kind == OP_REG) {
            int sz = src->reg_size;
            if (dst->kind == OP_REG && dst->reg_size != sz) {
                add_error(ctx, line, "ALU operand size mismatch");
                return -1;
            }
            if (dst->kind == OP_MEM && dst->mem_size && dst->mem_size != sz) {
                add_error(ctx, line, "ALU memory size mismatch");
                return -1;
            }
            if (sz == 2) eb_u8(eb, 0x66);
            if (emit_rex_if_needed(ctx, eb, line, (sz == 8), src->reg, rm_index_for_rex(dst), rm_base_for_rex(dst),
                                   needs_byte_rex(dst) || needs_byte_rex(src),
                                   dst->is_high8 || src->is_high8) != 0) return -1;
            eb_u8(eb, (uint8_t)((ext << 3) | (sz == 1 ? 0 : 1)));
            if (emit_modrm_rm(ctx, eb, line, src->reg, dst, &rip_patch) != 0) return -1;
            if (record_relocs && dst->kind == OP_MEM && dst->is_rip_rel && dst->sym_idx >= 0) {
                add_reloc(ctx, rip_patch, eb->pos, dst->sym_idx, RELOC_RIP32_ANY, dst->imm, line);
            }
            return 0;
        }
        /* reg, mem */
        if (dst->kind == OP_REG && src->kind == OP_MEM) {
            int sz = dst->reg_size;
            if (src->mem_size && src->mem_size != sz) {
                add_error(ctx, line, "ALU memory size mismatch");
                return -1;
            }
            if (sz == 2) eb_u8(eb, 0x66);
            if (emit_rex_if_needed(ctx, eb, line, (sz == 8), dst->reg, rm_index_for_rex(src), rm_base_for_rex(src),
                                   needs_byte_rex(dst), dst->is_high8) != 0) return -1;
            eb_u8(eb, (uint8_t)((ext << 3) | (sz == 1 ? 2 : 3)));
            if (emit_modrm_rm(ctx, eb, line, dst->reg, src, &rip_patch) != 0) return -1;
            if (record_relocs && src->is_rip_rel && src->sym_idx >= 0) {
                add_reloc(ctx, rip_patch, eb->pos, src->sym_idx, RELOC_RIP32_ANY, src->imm, line);
            }
            return 0;
        }
        /* r/m, imm */
        if ((dst->kind == OP_REG || dst->kind == OP_MEM) && src->kind == OP_IMM) {
            int sz = (dst->kind == OP_REG) ? dst->reg_size : (dst->mem_size ? dst->mem_size : 8);
            int64_t imm = src->imm;
            if (sz == 2) eb_u8(eb, 0x66);
            if (emit_rex_if_needed(ctx, eb, line, (sz == 8), 0, rm_index_for_rex(dst), rm_base_for_rex(dst),
                                   needs_byte_rex(dst), dst->is_high8) != 0) return -1;
            if (sz == 1) {
                if (dst->kind == OP_REG && dst->reg == 0 && !dst->is_high8 && ctx->opt_level >= 1) {
                    eb_u8(eb, (uint8_t)((ext << 3) | 4));
                } else {
                    eb_u8(eb, 0x80);
                    if (emit_modrm_rm(ctx, eb, line, ext, dst, &rip_patch) != 0) return -1;
                }
                eb_u8(eb, (uint8_t)(imm & 0xFF));
            } else if (fits_i8(imm) && ctx->opt_level >= 1) {
                /* Compact sign-extended imm8 form */
                eb_u8(eb, 0x83);
                if (emit_modrm_rm(ctx, eb, line, ext, dst, &rip_patch) != 0) return -1;
                eb_u8(eb, (uint8_t)(int8_t)imm);
            } else {
                if (!fits_i32(imm) && sz == 8) {
                    add_error(ctx, line, "immediate exceeds 32-bit range for ALU instruction");
                    return -1;
                }
                if (dst->kind == OP_REG && dst->reg == 0 && ctx->opt_level >= 1) {
                    /* Short accumulator immediate form */
                    eb_u8(eb, (uint8_t)((ext << 3) | 5));
                } else {
                    eb_u8(eb, 0x81);
                    if (emit_modrm_rm(ctx, eb, line, ext, dst, &rip_patch) != 0) return -1;
                }
                if (sz == 2) eb_u16(eb, (uint16_t)imm);
                else eb_u32(eb, (uint32_t)(int32_t)imm);
            }
            if (record_relocs && dst->kind == OP_MEM && dst->is_rip_rel && dst->sym_idx >= 0) {
                add_reloc(ctx, rip_patch, eb->pos, dst->sym_idx, RELOC_RIP32_ANY, dst->imm, line);
            }
            return 0;
        }
        add_error(ctx, line, "unsupported operand combination for ALU instruction");
        return -1;
    }

    (void)start_pos;
    (void)rip_sym;
    (void)rip_add;
    add_error(ctx, line, "unsupported instruction encoding");
    return -1;
}

/* Peephole and control-flow optimizer */

static int next_active_insn(struct compasm_ctx *ctx, int from) {
    for (int i = from + 1; i < ctx->insn_count; i++) {
        if (!ctx->insns[i].deleted) return i;
    }
    return -1;
}

static const struct asm_insn *next_exec_insn(struct compasm_ctx *ctx, int from) {
    for (int i = from + 1; i < ctx->insn_count; i++) {
        if (!ctx->insns[i].deleted && ctx->insns[i].op != OPK_LABEL) {
            return &ctx->insns[i];
        }
    }
    return NULL;
}

static int insn_reads_flags(const struct asm_insn *in) {
    if (!in) return 1;
    return (in->op == OPK_JCC || in->op == OPK_ADC || in->op == OPK_SBB);
}

static int is_power_of_two(int64_t v, int *out_shift) {
    if (v <= 1) return 0;
    uint64_t u = (uint64_t)v;
    if ((u & (u - 1ULL)) != 0) return 0;
    int s = 0;
    while ((u >> s) > 1ULL) s++;
    *out_shift = s;
    return 1;
}

static void run_peephole_optimizer(struct compasm_ctx *ctx) {
    int changed = 1;
    int passes = 0;

    while (changed && passes < 12) {
        changed = 0;
        passes++;

        for (int i = 0; i < ctx->insn_count; i++) {
            struct asm_insn *in = &ctx->insns[i];
            if (in->deleted || in->op == OPK_LABEL) continue;

            int nxt_i = next_active_insn(ctx, i);
            struct asm_insn *nxt = (nxt_i >= 0) ? &ctx->insns[nxt_i] : NULL;
            const struct asm_insn *nxt_exec = next_exec_insn(ctx, i);

            /* Remove redundant nop */
            if (in->op == OPK_NOP) {
                wrk_opt(in->line, "strip-nop", "removed redundant nop");
                in->deleted = 1;
                ctx->stats.opt_removed++;
                changed = 1;
                continue;
            }

            /* Remove redundant self-move */
            if (in->op == OPK_MOV && in->op_count == 2 &&
                in->ops[0].kind == OP_REG && in->ops[1].kind == OP_REG &&
                in->ops[0].reg == in->ops[1].reg &&
                in->ops[0].reg_size == in->ops[1].reg_size &&
                in->ops[0].is_high8 == in->ops[1].is_high8 &&
                in->ops[0].reg_size != 4) {
                wrk_opt(in->line, "dead-mov", "eliminated self-move (mov r, r)");
                in->deleted = 1;
                ctx->stats.opt_removed++;
                changed = 1;
                continue;
            }

            /* Shrink mov zero to xor */
            if (in->op == OPK_MOV && in->op_count == 2 &&
                in->ops[0].kind == OP_REG && in->ops[1].kind == OP_IMM &&
                in->ops[1].imm == 0 &&
                (in->ops[0].reg_size == 8 || in->ops[0].reg_size == 4) &&
                !insn_reads_flags(nxt_exec)) {
                wrk_opt(in->line, "zero-idiom", "mov r, 0 -> xor r32, r32");
                in->op = OPK_XOR;
                in->ops[0].reg_size = 4; /* 32-bit xor zero-extends */
                in->ops[1] = in->ops[0];
                ctx->stats.opt_shrunk++;
                changed = 1;
                continue;
            }

            /* Shrink cmp zero to test */
            if (in->op == OPK_CMP && in->op_count == 2 &&
                in->ops[0].kind == OP_REG && in->ops[1].kind == OP_IMM &&
                in->ops[1].imm == 0) {
                wrk_opt(in->line, "cmp-zero", "cmp r, 0 -> test r, r");
                in->op = OPK_TEST;
                in->ops[1] = in->ops[0];
                ctx->stats.opt_shrunk++;
                changed = 1;
                continue;
            }

            /* Remove identity zero ALU op */
            if ((in->op == OPK_ADD || in->op == OPK_SUB || in->op == OPK_OR ||
                 in->op == OPK_XOR || in->op == OPK_SHL || in->op == OPK_SHR ||
                 in->op == OPK_SAR) &&
                in->op_count == 2 && in->ops[0].kind == OP_REG &&
                in->ops[1].kind == OP_IMM && in->ops[1].imm == 0 &&
                !insn_reads_flags(nxt_exec)) {
                wrk_opt(in->line, "alu-identity", "removed no-op ALU with imm 0");
                in->deleted = 1;
                ctx->stats.opt_removed++;
                changed = 1;
                continue;
            }

            /* Strength-reduce imul by constant */
            if (in->op == OPK_IMUL && in->op_count == 2 &&
                in->ops[0].kind == OP_REG && in->ops[1].kind == OP_IMM &&
                !insn_reads_flags(nxt_exec)) {
                int sh = 0;
                if (in->ops[1].imm == 1) {
                    wrk_opt(in->line, "imul-one", "removed identity imul r, 1");
                    in->deleted = 1;
                    ctx->stats.opt_removed++;
                    changed = 1;
                    continue;
                } else if (in->ops[1].imm == 0 &&
                           (in->ops[0].reg_size == 8 || in->ops[0].reg_size == 4)) {
                    wrk_opt(in->line, "imul-zero", "imul r, 0 -> xor r32, r32");
                    in->op = OPK_XOR;
                    in->ops[0].reg_size = 4;
                    in->ops[1] = in->ops[0];
                    ctx->stats.opt_shrunk++;
                    changed = 1;
                    continue;
                } else if (is_power_of_two(in->ops[1].imm, &sh)) {
                    wrk_opt(in->line, "strength-reduce", "imul r, 2^k -> shl r, k");
                    in->op = OPK_SHL;
                    in->ops[1].imm = sh;
                    ctx->stats.opt_shrunk++;
                    changed = 1;
                    continue;
                }
            }

            /* Remove fallthrough jump to label */
            if (in->op == OPK_JMP && in->op_count == 1 && in->ops[0].kind == OP_SYM &&
                nxt && nxt->op == OPK_LABEL && nxt->sym_idx == in->ops[0].sym_idx) {
                wrk_opt(in->line, "fallthrough-jmp", "removed redundant jmp to next label");
                in->deleted = 1;
                ctx->stats.opt_removed++;
                changed = 1;
                continue;
            }

            /* Remove unreachable code after terminator */
            if ((in->op == OPK_JMP || in->op == OPK_RET) && nxt && nxt->op != OPK_LABEL) {
                wrk_opt(nxt->line, "dead-code", "eliminated unreachable instruction");
                nxt->deleted = 1;
                ctx->stats.opt_removed++;
                changed = 1;
                continue;
            }

            /* Simplify adjacent push/pop pair */
            if (in->op == OPK_PUSH && nxt && nxt->op == OPK_POP &&
                in->ops[0].kind == OP_REG && nxt->ops[0].kind == OP_REG &&
                in->ops[0].reg_size == nxt->ops[0].reg_size) {
                if (in->ops[0].reg == nxt->ops[0].reg) {
                    wrk_opt(in->line, "stack-cancel", "eliminated push r / pop r pair");
                    in->deleted = 1;
                    nxt->deleted = 1;
                    ctx->stats.opt_removed += 2;
                    changed = 1;
                    continue;
                } else {
                    wrk_opt(in->line, "stack-to-mov", "push rA / pop rB -> mov rB, rA");
                    in->op = OPK_MOV;
                    in->op_count = 2;
                    in->ops[1] = in->ops[0];
                    in->ops[0] = nxt->ops[0];
                    nxt->deleted = 1;
                    ctx->stats.opt_folded++;
                    changed = 1;
                    continue;
                }
            }

            /* Eliminate overwritten immediate load */
            if (in->op == OPK_MOV && nxt && nxt->op == OPK_MOV &&
                in->ops[0].kind == OP_REG && nxt->ops[0].kind == OP_REG &&
                in->ops[0].reg == nxt->ops[0].reg &&
                in->ops[0].reg_size == nxt->ops[0].reg_size &&
                in->ops[1].kind == OP_IMM && nxt->ops[1].kind == OP_IMM) {
                wrk_opt(in->line, "dead-store", "eliminated overwritten mov r, imm");
                in->deleted = 1;
                ctx->stats.opt_removed++;
                changed = 1;
                continue;
            }

            /* Fold consecutive add/sub immediates */
            if ((in->op == OPK_ADD || in->op == OPK_SUB) && nxt &&
                (nxt->op == OPK_ADD || nxt->op == OPK_SUB) &&
                in->ops[0].kind == OP_REG && nxt->ops[0].kind == OP_REG &&
                in->ops[0].reg == nxt->ops[0].reg &&
                in->ops[0].reg_size == nxt->ops[0].reg_size &&
                in->ops[1].kind == OP_IMM && nxt->ops[1].kind == OP_IMM &&
                !insn_reads_flags(next_exec_insn(ctx, nxt_i))) {
                int64_t d1 = (in->op == OPK_ADD) ? in->ops[1].imm : -in->ops[1].imm;
                int64_t d2 = (nxt->op == OPK_ADD) ? nxt->ops[1].imm : -nxt->ops[1].imm;
                int64_t total = d1 + d2;
                if (fits_i32(total)) {
                    wrk_opt(in->line, "const-fold", "merged consecutive add/sub immediates");
                    if (total >= 0) {
                        in->op = OPK_ADD;
                        in->ops[1].imm = total;
                    } else {
                        in->op = OPK_SUB;
                        in->ops[1].imm = -total;
                    }
                    nxt->deleted = 1;
                    ctx->stats.opt_folded++;
                    changed = 1;
                    continue;
                }
            }
        }
    }
}

/* Layout, relaxation, emission, and linking */

static int compute_layout(struct compasm_ctx *ctx) {
    uint32_t off = 0;
    for (int i = 0; i < ctx->insn_count; i++) {
        struct asm_insn *in = &ctx->insns[i];
        in->offset = off;
        if (in->deleted) {
            in->size = 0;
            continue;
        }
        if (in->op == OPK_LABEL) {
            ctx->syms[in->sym_idx].value = (int64_t)off;
            in->size = 0;
            continue;
        }
        struct emit_buf eb = { NULL, 0, MAX_TEXT, 0 };
        if (encode_insn(ctx, in, &eb, 0) != 0) {
            return -1;
        }
        in->size = (uint8_t)eb.pos;
        off += eb.pos;
    }
    ctx->text_len = off;
    return 0;
}

static void relax_branches(struct compasm_ctx *ctx) {
    /* Shrink eligible branches to rel8 */
    for (int iter = 0; iter < 16; iter++) {
        int shrunk = 0;
        for (int i = 0; i < ctx->insn_count; i++) {
            struct asm_insn *in = &ctx->insns[i];
            if (in->deleted || in->is_short) continue;
            if ((in->op == OPK_JMP || in->op == OPK_JCC) &&
                in->op_count == 1 && in->ops[0].kind == OP_SYM) {
                int sidx = in->ops[0].sym_idx;
                if (sidx >= 0 && ctx->syms[sidx].defined &&
                    ctx->syms[sidx].section == SEC_TEXT) {
                    int64_t target = ctx->syms[sidx].value + in->ops[0].imm;
                    int64_t disp = target - (int64_t)(in->offset + 2);
                    if (fits_i8(disp)) {
                        in->is_short = 1;
                        ctx->stats.opt_branches++;
                        shrunk = 1;
                    }
                }
            }
        }
        if (!shrunk) break;
        if (compute_layout(ctx) != 0) break;
        wrk_num("RELAX", "fixed-point short-branch relaxation -> .text", (int64_t)ctx->text_len, "bytes");
    }
}

static int assemble_pipeline(struct compasm_ctx *ctx, const char *filename,
                             const char *src, size_t src_len, int opt_level) {
    memset(ctx, 0, sizeof(*ctx));
    ctx->opt_level = opt_level;
    ctx->entry_sym = -1;
    ctx->stats.opt_level = opt_level;
    strncpy(ctx->diag.filename, filename ? filename : "<buffer>", FS_MAX_PATH - 1);

    uint64_t t0 = read_tsc64();

    /* Pass 1: parse source lines */
    wrk_kv("PARSE", "lexing & building IR for", ctx->diag.filename);
    int line_no = 1;
    size_t pos = 0;
    while (pos <= src_len) {
        char line_buf[256];
        size_t llen = 0;
        while (pos < src_len && src[pos] != '\n') {
            if (llen < sizeof(line_buf) - 1) {
                line_buf[llen++] = src[pos];
            }
            pos++;
        }
        line_buf[llen] = '\0';
        parse_line(ctx, line_buf, line_no);
        if (pos >= src_len) break;
        pos++;
        line_no++;
    }

    wrk_num("PARSE", "IR nodes emitted", ctx->insn_count, "nodes");
    wrk_num("PARSE", "symbols registered", ctx->sym_count, "syms");
    if (ctx->data_len > 0) {
        wrk_num("PARSE", ".data section built", (int64_t)ctx->data_len, "bytes");
    }

    if (ctx->diag.error_count > 0) {
        wrk_num("PARSE", "aborting due to syntax errors", ctx->diag.error_count, "errors");
        ctx->stats.compile_cycles = read_tsc64() - t0;
        return -1;
    }

    /* Fold forward EQU constants */
    for (int i = 0; i < ctx->insn_count; i++) {
        struct asm_insn *in = &ctx->insns[i];
        if (in->op == OPK_LABEL) continue;
        for (int k = 0; k < in->op_count; k++) {
            struct asm_operand *o = &in->ops[k];
            if (o->kind == OP_SYM && o->sym_idx >= 0 &&
                ctx->syms[o->sym_idx].defined &&
                ctx->syms[o->sym_idx].kind == SYM_EQU) {
                o->kind = OP_IMM;
                o->imm += ctx->syms[o->sym_idx].value;
                o->sym_idx = -1;
            }
        }
    }

    /* Verify all symbols defined */
    for (int i = 0; i < ctx->sym_count; i++) {
        if (!ctx->syms[i].defined) {
            add_error2(ctx, ctx->syms[i].line, "undefined symbol", ctx->syms[i].name);
        }
    }
    if (ctx->diag.error_count > 0) {
        wrk_num("SYM", "unresolved symbol errors", ctx->diag.error_count, "errors");
        ctx->stats.compile_cycles = read_tsc64() - t0;
        return -1;
    }
    wrk_step("SYM", "all symbols validated & EQU constants folded");

    /* Append trailing ret guard */
    int last_idx = -1;
    for (int i = ctx->insn_count - 1; i >= 0; i--) {
        if (ctx->insns[i].op != OPK_LABEL) {
            last_idx = i;
            break;
        }
    }
    if (last_idx >= 0) {
        int lop = ctx->insns[last_idx].op;
        if (lop != OPK_RET && lop != OPK_JMP && lop != OPK_INT && lop != OPK_SYSCALL) {
            if (ctx->insn_count < MAX_INSNS) {
                struct asm_insn *ret_in = &ctx->insns[ctx->insn_count++];
                memset(ret_in, 0, sizeof(*ret_in));
                ret_in->op = OPK_RET;
                ret_in->line = ctx->insns[last_idx].line;
                wrk_step("SAFE", "appended implicit trailing 'ret' guard");
            }
        }
    } else if (ctx->insn_count < MAX_INSNS) {
        struct asm_insn *ret_in = &ctx->insns[ctx->insn_count++];
        memset(ret_in, 0, sizeof(*ret_in));
        ret_in->op = OPK_RET;
        ret_in->line = 1;
    }

    /* Measure unoptimized baseline size */
    int saved_opt = ctx->opt_level;
    ctx->opt_level = 0;
    if (compute_layout(ctx) != 0) {
        ctx->stats.compile_cycles = read_tsc64() - t0;
        return -1;
    }
    ctx->stats.raw_text_bytes = ctx->text_len;
    wrk_num("BASE", "unoptimized -O0 baseline .text size", (int64_t)ctx->stats.raw_text_bytes, "bytes");

    /* Pass 2: optimize and relax */
    ctx->opt_level = saved_opt;
    if (ctx->opt_level >= 1) {
        wrk_step("OPT", "running multi-pass peephole & strength-reduction optimizer");
        run_peephole_optimizer(ctx);
    }

    if (compute_layout(ctx) != 0) {
        ctx->stats.compile_cycles = read_tsc64() - t0;
        return -1;
    }
    if (ctx->opt_level >= 1) {
        relax_branches(ctx);
    }

    /* Pass 3: emit machine code */
    wrk_step("OBJ", "encoding x86_64 opcodes & building in-memory DASO (.o) object");
    ctx->reloc_count = 0;
    struct emit_buf eb = { ctx->text, 0, MAX_TEXT, 0 };
    for (int i = 0; i < ctx->insn_count; i++) {
        struct asm_insn *in = &ctx->insns[i];
        if (in->deleted || in->op == OPK_LABEL) continue;
        if (encode_insn(ctx, in, &eb, 1) != 0) {
            ctx->stats.compile_cycles = read_tsc64() - t0;
            return -1;
        }
    }
    if (eb.overflow) {
        add_error(ctx, 1, ".text section overflow (max 3072 bytes)");
        ctx->stats.compile_cycles = read_tsc64() - t0;
        return -1;
    }
    ctx->text_len = eb.pos;
    wrk_num("OBJ", "encoded .text machine code", (int64_t)ctx->text_len, "bytes");

    /* Pass 4: apply PIC relocations */
    uint32_t data_base = (ctx->text_len + 7U) & ~7U;
    wrk_num("LINK", "linking PIC layout (relocations to resolve)", ctx->reloc_count, "relocs");
    for (int i = 0; i < ctx->reloc_count; i++) {
        struct asm_reloc *r = &ctx->relocs[i];
        struct asm_sym *s = &ctx->syms[r->sym_idx];
        int64_t target = (s->section == SEC_DATA)
                             ? ((int64_t)data_base + s->value + r->addend)
                             : (s->value + r->addend);
        int64_t disp = target - (int64_t)r->next_ip;

        if (r->kind == RELOC_REL8_TEXT) {
            if (!fits_i8(disp)) {
                add_error(ctx, r->line, "short branch target out of 8-bit range (-128..127)");
                ctx->stats.compile_cycles = read_tsc64() - t0;
                return -1;
            }
            ctx->text[r->offset] = (uint8_t)(int8_t)disp;
            wrk_reloc(s->name, r->offset, disp, "REL8");
        } else {
            if (!fits_i32(disp)) {
                add_error(ctx, r->line, "relocation target out of 32-bit range");
                ctx->stats.compile_cycles = read_tsc64() - t0;
                return -1;
            }
            int32_t d32 = (int32_t)disp;
            ctx->text[r->offset + 0] = (uint8_t)(d32 & 0xFF);
            ctx->text[r->offset + 1] = (uint8_t)((d32 >> 8) & 0xFF);
            ctx->text[r->offset + 2] = (uint8_t)((d32 >> 16) & 0xFF);
            ctx->text[r->offset + 3] = (uint8_t)((d32 >> 24) & 0xFF);
            wrk_reloc(s->name, r->offset, disp,
                      r->kind == RELOC_RIP32_ANY ? "RIP32" : "REL32");
        }
    }

    ctx->stats.opt_text_bytes = ctx->text_len;
    ctx->stats.data_bytes = ctx->data_len;
    ctx->stats.sym_count = (uint32_t)ctx->sym_count;
    ctx->stats.reloc_count = (uint32_t)ctx->reloc_count;
    ctx->stats.compile_cycles = read_tsc64() - t0;
    return 0;
}

/* Public API and CLI command */

int compasm_is_dasx(const char *data, size_t size) {
    if (!data || size < sizeof(struct dasx_header)) return 0;
    return (data[0] == DASX_MAGIC_0 && data[1] == DASX_MAGIC_1 &&
            data[2] == DASX_MAGIC_2 && data[3] == DASX_MAGIC_3);
}

const struct compasm_diag_report *compasm_get_last_diag(void) {
    return &g_last_diag;
}

int compasm_check_buffer(const char *filename, const char *src, size_t src_len,
                         struct compasm_diag_report *out_report) {
    struct compasm_ctx *ctx = (struct compasm_ctx *)malloc(sizeof(struct compasm_ctx));
    if (!ctx) {
        if (out_report) out_report->error_count = 0;
        return 0;
    }
    int res = assemble_pipeline(ctx, filename, src, src_len, 2);
    if (out_report) {
        *out_report = ctx->diag;
    }
    free(ctx);
    return res;
}

static void print_u64_dec(uint64_t val) {
    char buf[24];
    int i = 0;
    if (val == 0) { vga_putchar('0'); return; }
    while (val > 0 && i < 22) {
        buf[i++] = (char)('0' + (val % 10ULL));
        val /= 10ULL;
    }
    while (i > 0) vga_putchar(buf[--i]);
}

static void print_hex64(uint64_t val) {
    char hex[17];
    utoa_hex(val, hex);
    vga_puts("0x");
    vga_puts(hex);
}

static void print_source_line(const char *src, size_t src_len, int target_line) {
    int line = 1;
    size_t pos = 0;
    while (pos < src_len && line < target_line) {
        if (src[pos] == '\n') line++;
        pos++;
    }
    if (line != target_line) return;
    vga_set_color(VGA_COLOR_DARK_GREY, VGA_COLOR_BLACK);
    vga_puts("    | ");
    vga_set_color(VGA_COLOR_YELLOW, VGA_COLOR_BLACK);
    size_t col = 0;
    while (pos < src_len && src[pos] != '\n' && col < 70) {
        vga_putchar(src[pos]);
        pos++;
        col++;
    }
    vga_putchar('\n');
    vga_set_color(VGA_COLOR_WHITE, VGA_COLOR_BLACK);
}

int compasm_exec_file(const char *resolved_path, int quiet) {
    struct fs_file *f = fs_find(resolved_path);
    if (!f || f->is_dir) {
        if (!quiet) {
            vga_set_color(VGA_COLOR_LIGHT_RED, VGA_COLOR_BLACK);
            vga_puts("run: executable not found: ");
            vga_puts(resolved_path);
            vga_putchar('\n');
            vga_set_color(VGA_COLOR_WHITE, VGA_COLOR_BLACK);
            sound_err_beep();
        }
        return 1;
    }
    if (!compasm_is_dasx(f->data, f->size)) {
        if (!quiet) {
            vga_set_color(VGA_COLOR_LIGHT_RED, VGA_COLOR_BLACK);
            vga_puts("run: '");
            vga_puts(resolved_path);
            vga_puts("' is not a valid DASX executable (compile with 'compasm')\n");
            vga_set_color(VGA_COLOR_WHITE, VGA_COLOR_BLACK);
            sound_err_beep();
        }
        return 1;
    }

    struct dasx_header hdr;
    memcpy(&hdr, f->data, sizeof(hdr));
    if (hdr.text_size == 0 || hdr.text_size > MAX_TEXT || hdr.data_size > MAX_DATA) {
        if (!quiet) {
            vga_set_color(VGA_COLOR_LIGHT_RED, VGA_COLOR_BLACK);
            vga_puts("run: corrupted DASX executable header\n");
            vga_set_color(VGA_COLOR_WHITE, VGA_COLOR_BLACK);
            sound_err_beep();
        }
        return 1;
    }
    uint32_t data_base = (hdr.text_size + 7U) & ~7U;
    uint32_t payload_size = data_base + hdr.data_size;

    if (sizeof(hdr) + payload_size > f->size || hdr.entry_off >= hdr.text_size) {
        if (!quiet) {
            vga_set_color(VGA_COLOR_LIGHT_RED, VGA_COLOR_BLACK);
            vga_puts("run: corrupted DASX executable header\n");
            vga_set_color(VGA_COLOR_WHITE, VGA_COLOR_BLACK);
            sound_err_beep();
        }
        return 1;
    }

    const uint8_t *payload = (const uint8_t *)(f->data + sizeof(hdr));
    uint32_t csum = fnv1a_32(payload, payload_size);
    wrk_hex("EXEC", "verified DASX FNV-1a checksum", csum);
    if (csum != hdr.checksum) {
        if (!quiet) {
            vga_set_color(VGA_COLOR_LIGHT_RED, VGA_COLOR_BLACK);
            vga_puts("run: DASX checksum verification failed!\n");
            vga_set_color(VGA_COLOR_WHITE, VGA_COLOR_BLACK);
            sound_err_beep();
        }
        return 1;
    }

    uint8_t *exec_mem = (uint8_t *)malloc(payload_size + 16);
    if (!exec_mem) {
        if (!quiet) {
            vga_puts("run: out of kernel heap memory\n");
            sound_err_beep();
        }
        return 1;
    }
    memcpy(exec_mem, payload, payload_size);
    exec_mem[payload_size] = 0xC3; /* Safety ret guard */
    wrk_hex("EXEC", "loaded PIC image into executable RAM at", (uint64_t)(uintptr_t)exec_mem);
    wrk_hex("EXEC", "jumping via trampoline to entry point", (uint64_t)(uintptr_t)(exec_mem + hdr.entry_off));

    if (!quiet) {
        vga_set_color(VGA_COLOR_DARK_GREY, VGA_COLOR_BLACK);
        vga_puts("[RUN] ");
        vga_puts(resolved_path);
        vga_puts(" (");
        print_u64_dec(hdr.text_size);
        vga_puts("B code, ");
        print_u64_dec(hdr.data_size);
        vga_puts("B data)\n");
        vga_set_color(VGA_COLOR_WHITE, VGA_COLOR_BLACK);
    }

    uint64_t t0 = read_tsc64();
    uint64_t ret_val = compasm_exec_trampoline(exec_mem + hdr.entry_off);
    uint64_t cycles = read_tsc64() - t0;

    free(exec_mem);
    wrk_step("EXEC", "trampoline returned cleanly; executable heap freed");

    vga_set_color(VGA_COLOR_LIGHT_CYAN, VGA_COLOR_BLACK);
    vga_puts("[EXIT] RAX=");
    vga_set_color(VGA_COLOR_LIGHT_GREEN, VGA_COLOR_BLACK);
    print_u64_dec(ret_val);
    vga_set_color(VGA_COLOR_LIGHT_GREY, VGA_COLOR_BLACK);
    vga_puts(" (");
    print_hex64(ret_val);
    vga_puts(") | ");
    print_u64_dec(cycles);
    vga_puts(" cycles\n");
    vga_set_color(VGA_COLOR_WHITE, VGA_COLOR_BLACK);
    return 0;
}

static void derive_out_path(const char *src_path, const char *new_ext, char *out_path) {
    strncpy(out_path, src_path, FS_MAX_PATH - 1);
    out_path[FS_MAX_PATH - 1] = '\0';
    size_t len = strlen(out_path);
    /* Strip .asm or .s suffix */
    if (len > 4 && strcasecmp_local(out_path + len - 4, ".asm") == 0) {
        out_path[len - 4] = '\0';
    } else if (len > 2 && strcasecmp_local(out_path + len - 2, ".s") == 0) {
        out_path[len - 2] = '\0';
    }
    if (new_ext && new_ext[0]) {
        strncat(out_path, new_ext, FS_MAX_PATH - strlen(out_path) - 1);
    }
    if (strcmp(out_path, src_path) == 0) {
        strncat(out_path, ".out", FS_MAX_PATH - strlen(out_path) - 1);
    }
}

static int write_fs_binary(const char *path, const uint8_t *data, size_t size) {
    int existed = (fs_find(path) != NULL);
    if (!existed) {
        if (fs_create(path) != 0) {
            return -1;
        }
    }
    if (fs_write(path, (const char *)data, size) != 0) {
        return -1;
    }
    fs_log_change(existed ? "EDITED" : "CREATED", "root", path);
    return 0;
}

int compasm_compile_file(const char *resolved_src, const char *resolved_out,
                         int opt_level, int keep_obj, int dump_hex,
                         int check_only, int run_after, int quiet) {
    wrk_kv("READ", "loading ASM source from VFS", resolved_src);
    struct fs_file *src_file = fs_find(resolved_src);
    if (!src_file || src_file->is_dir) {
        if (!quiet) {
            vga_set_color(VGA_COLOR_LIGHT_RED, VGA_COLOR_BLACK);
            vga_puts("compasm: source file not found: ");
            vga_puts(resolved_src);
            vga_putchar('\n');
            vga_set_color(VGA_COLOR_WHITE, VGA_COLOR_BLACK);
            sound_err_beep();
        }
        return 1;
    }
    wrk_num("READ", "source payload loaded", (int64_t)src_file->size, "bytes");

    wrk_num("ALLOC", "allocating compiler workspace on kernel heap", (int64_t)sizeof(struct compasm_ctx), "bytes");
    struct compasm_ctx *ctx = (struct compasm_ctx *)malloc(sizeof(struct compasm_ctx));
    if (!ctx) {
        if (!quiet) {
            vga_puts("compasm: out of kernel heap memory\n");
            sound_err_beep();
        }
        return 1;
    }

    int res = assemble_pipeline(ctx, resolved_src, src_file->data, src_file->size, opt_level);
    g_last_diag = ctx->diag;

    if (res != 0) {
        if (!quiet) {
            vga_set_color(VGA_COLOR_LIGHT_RED, VGA_COLOR_BLACK);
            vga_puts("compasm: compilation failed with ");
            print_u64_dec((uint64_t)ctx->diag.error_count);
            vga_puts(ctx->diag.error_count == 1 ? " error:\n" : " errors:\n");
            for (int i = 0; i < ctx->diag.error_count; i++) {
                vga_set_color(VGA_COLOR_WHITE, VGA_COLOR_BLACK);
                vga_puts("  ");
                vga_puts(resolved_src);
                vga_puts(":");
                vga_set_color(VGA_COLOR_YELLOW, VGA_COLOR_BLACK);
                print_u64_dec((uint64_t)ctx->diag.errors[i].line);
                vga_set_color(VGA_COLOR_LIGHT_RED, VGA_COLOR_BLACK);
                vga_puts(": error: ");
                vga_set_color(VGA_COLOR_WHITE, VGA_COLOR_BLACK);
                vga_puts(ctx->diag.errors[i].msg);
                vga_putchar('\n');
                print_source_line(src_file->data, src_file->size, ctx->diag.errors[i].line);
            }
            vga_set_color(VGA_COLOR_LIGHT_CYAN, VGA_COLOR_BLACK);
            vga_puts("Tip: run 'em ");
            vga_puts(resolved_src);
            vga_puts("' to jump straight to the highlighted error line.\n");
            vga_set_color(VGA_COLOR_WHITE, VGA_COLOR_BLACK);
            sound_err_beep();
        }
        free(ctx);
        return 1;
    }

    /* Resolve executable entry offset */
    uint32_t entry_off = 0;
    if (ctx->entry_sym >= 0 && ctx->syms[ctx->entry_sym].defined &&
        ctx->syms[ctx->entry_sym].section == SEC_TEXT) {
        entry_off = (uint32_t)ctx->syms[ctx->entry_sym].value;
    } else {
        int s_start = find_sym(ctx, "_start");
        int s_main  = find_sym(ctx, "main");
        if (s_start >= 0 && ctx->syms[s_start].section == SEC_TEXT) {
            entry_off = (uint32_t)ctx->syms[s_start].value;
        } else if (s_main >= 0 && ctx->syms[s_main].section == SEC_TEXT) {
            entry_off = (uint32_t)ctx->syms[s_main].value;
        }
    }

    char out_path[FS_MAX_PATH];
    if (resolved_out && resolved_out[0]) {
        strncpy(out_path, resolved_out, FS_MAX_PATH - 1);
        out_path[FS_MAX_PATH - 1] = '\0';
    } else {
        derive_out_path(resolved_src, "", out_path);
    }

    /* Emit optional .o object file */
    char obj_path[FS_MAX_PATH];
    obj_path[0] = '\0';
    if (keep_obj && !check_only) {
        derive_out_path(resolved_src, ".o", obj_path);
        size_t obj_sz = sizeof(struct daso_header) + ctx->text_len + ctx->data_len +
                        (size_t)ctx->sym_count * sizeof(struct daso_sym_disk) +
                        (size_t)ctx->reloc_count * sizeof(struct daso_reloc_disk);
        if (obj_sz < FS_MAX_FILESIZE) {
            uint8_t *obuf = (uint8_t *)malloc(obj_sz);
            if (obuf) {
                struct daso_header oh;
                oh.magic[0] = DASO_MAGIC_0; oh.magic[1] = DASO_MAGIC_1;
                oh.magic[2] = DASO_MAGIC_2; oh.magic[3] = DASO_MAGIC_3;
                oh.version = 1;
                oh.flags = (opt_level > 0) ? 1 : 0;
                oh.text_size = ctx->text_len;
                oh.data_size = ctx->data_len;
                oh.sym_count = (uint32_t)ctx->sym_count;
                oh.reloc_count = (uint32_t)ctx->reloc_count;
                oh.entry_off = entry_off;
                size_t p = 0;
                memcpy(obuf + p, &oh, sizeof(oh)); p += sizeof(oh);
                memcpy(obuf + p, ctx->text, ctx->text_len); p += ctx->text_len;
                memcpy(obuf + p, ctx->data, ctx->data_len); p += ctx->data_len;
                for (int i = 0; i < ctx->sym_count; i++) {
                    struct daso_sym_disk ds;
                    memset(&ds, 0, sizeof(ds));
                    strncpy(ds.name, ctx->syms[i].name, sizeof(ds.name) - 1);
                    ds.value = (uint32_t)ctx->syms[i].value;
                    ds.section = (uint8_t)ctx->syms[i].section;
                    ds.flags = (uint8_t)(ctx->syms[i].is_global ? 1 : 0);
                    memcpy(obuf + p, &ds, sizeof(ds)); p += sizeof(ds);
                }
                for (int i = 0; i < ctx->reloc_count; i++) {
                    struct daso_reloc_disk dr;
                    memset(&dr, 0, sizeof(dr));
                    dr.offset = ctx->relocs[i].offset;
                    dr.sym_idx = (uint32_t)ctx->relocs[i].sym_idx;
                    dr.kind = (uint8_t)ctx->relocs[i].kind;
                    memcpy(obuf + p, &dr, sizeof(dr)); p += sizeof(dr);
                }
                if (write_fs_binary(obj_path, obuf, p) == 0) {
                    wrk_kv("OBJ", "emitted kept DASO (.o) object file", obj_path);
                } else {
                    obj_path[0] = '\0';
                }
                free(obuf);
            }
        }
    }

    /* Package linked PIC DASX binary */
    uint32_t data_base = (ctx->text_len + 7U) & ~7U;
    uint32_t payload_size = data_base + ctx->data_len;
    size_t total_bin = sizeof(struct dasx_header) + payload_size;

    if (!check_only) {
        if (total_bin >= FS_MAX_FILESIZE) {
            if (!quiet) {
                vga_set_color(VGA_COLOR_LIGHT_RED, VGA_COLOR_BLACK);
                vga_puts("compasm: linked binary exceeds max filesystem file size\n");
                vga_set_color(VGA_COLOR_WHITE, VGA_COLOR_BLACK);
                sound_err_beep();
            }
            free(ctx);
            return 1;
        }
        uint8_t *bin = (uint8_t *)calloc(1, total_bin);
        if (!bin) {
            free(ctx);
            return 1;
        }
        memcpy(bin + sizeof(struct dasx_header), ctx->text, ctx->text_len);
        if (ctx->data_len > 0) {
            memcpy(bin + sizeof(struct dasx_header) + data_base, ctx->data, ctx->data_len);
        }
        struct dasx_header hdr;
        hdr.magic[0] = DASX_MAGIC_0; hdr.magic[1] = DASX_MAGIC_1;
        hdr.magic[2] = DASX_MAGIC_2; hdr.magic[3] = DASX_MAGIC_3;
        hdr.version = 1;
        hdr.flags = (uint16_t)(1U | (opt_level > 0 ? 2U : 0U));
        hdr.entry_off = entry_off;
        hdr.text_size = ctx->text_len;
        hdr.data_size = ctx->data_len;
        hdr.checksum = fnv1a_32(bin + sizeof(struct dasx_header), payload_size);
        memcpy(bin, &hdr, sizeof(hdr));

        wrk_hex("PACK", "packaged DASX header + PIC payload, FNV-1a", hdr.checksum);
        wrk_num("PACK", "final executable image size", (int64_t)total_bin, "bytes");

        if (write_fs_binary(out_path, bin, total_bin) != 0) {
            free(bin);
            if (!quiet) {
                vga_set_color(VGA_COLOR_LIGHT_RED, VGA_COLOR_BLACK);
                vga_puts("compasm: failed to write output executable (filesystem full?)\n");
                vga_set_color(VGA_COLOR_WHITE, VGA_COLOR_BLACK);
                sound_err_beep();
            }
            free(ctx);
            return 1;
        }
        wrk_kv("WRITE", "committed executable to VFS", out_path);
        free(bin);
    }

    /* Print build summary */
    if (!quiet) {
        vga_set_color(VGA_COLOR_LIGHT_CYAN, VGA_COLOR_BLACK);
        vga_puts("[COMPASM] ");
        vga_set_color(VGA_COLOR_WHITE, VGA_COLOR_BLACK);
        vga_puts(resolved_src);
        vga_puts(" -> ");
        if (check_only) {
            vga_set_color(VGA_COLOR_LIGHT_GREEN, VGA_COLOR_BLACK);
            vga_puts("SYNTAX OK\n");
        } else {
            vga_set_color(VGA_COLOR_LIGHT_GREEN, VGA_COLOR_BLACK);
            vga_puts(out_path);
            vga_set_color(VGA_COLOR_LIGHT_GREY, VGA_COLOR_BLACK);
            vga_puts(" (in-mem .o -> PIC DASX, -O");
            print_u64_dec((uint64_t)opt_level);
            vga_puts(")\n");
        }

        vga_set_color(VGA_COLOR_LIGHT_GREY, VGA_COLOR_BLACK);
        vga_puts("  Code: ");
        vga_set_color(VGA_COLOR_WHITE, VGA_COLOR_BLACK);
        print_u64_dec(ctx->stats.opt_text_bytes);
        vga_puts(" B");
        if (opt_level > 0 && ctx->stats.raw_text_bytes > ctx->stats.opt_text_bytes) {
            uint32_t saved = ctx->stats.raw_text_bytes - ctx->stats.opt_text_bytes;
            uint32_t pct = (saved * 100U) / (ctx->stats.raw_text_bytes ? ctx->stats.raw_text_bytes : 1U);
            vga_set_color(VGA_COLOR_LIGHT_GREEN, VGA_COLOR_BLACK);
            vga_puts(" (was ");
            print_u64_dec(ctx->stats.raw_text_bytes);
            vga_puts(" B, -");
            print_u64_dec(saved);
            vga_puts(" B / -");
            print_u64_dec(pct);
            vga_puts("%)");
        }
        vga_set_color(VGA_COLOR_LIGHT_GREY, VGA_COLOR_BLACK);
        vga_puts(" | Data: ");
        vga_set_color(VGA_COLOR_WHITE, VGA_COLOR_BLACK);
        print_u64_dec(ctx->stats.data_bytes);
        vga_puts(" B | Syms: ");
        print_u64_dec(ctx->stats.sym_count);
        vga_puts(" | Relocs: ");
        print_u64_dec(ctx->stats.reloc_count);
        vga_putchar('\n');

        if (opt_level > 0) {
            vga_set_color(VGA_COLOR_DARK_GREY, VGA_COLOR_BLACK);
            vga_puts("  Opt passes: shrunk=");
            print_u64_dec(ctx->stats.opt_shrunk);
            vga_puts(" folded=");
            print_u64_dec(ctx->stats.opt_folded);
            vga_puts(" dead=");
            print_u64_dec(ctx->stats.opt_removed);
            vga_puts(" short_br=");
            print_u64_dec(ctx->stats.opt_branches);
            vga_puts(" | ");
            print_u64_dec(ctx->stats.compile_cycles);
            vga_puts(" cycles\n");
        }
        if (keep_obj && obj_path[0]) {
            vga_set_color(VGA_COLOR_LIGHT_GREY, VGA_COLOR_BLACK);
            vga_puts("  Object kept: ");
            vga_puts(obj_path);
            vga_putchar('\n');
        }
        if (dump_hex) {
            vga_set_color(VGA_COLOR_LIGHT_CYAN, VGA_COLOR_BLACK);
            vga_puts("  .text machine code:\n");
            vga_set_color(VGA_COLOR_WHITE, VGA_COLOR_BLACK);
            char hx[17];
            for (uint32_t i = 0; i < ctx->text_len; i++) {
                if ((i & 15U) == 0) vga_puts("    ");
                utoa_hex(ctx->text[i], hx);
                if (ctx->text[i] < 16) vga_putchar('0');
                vga_puts(hx);
                vga_putchar(' ');
                if ((i & 15U) == 15U || i + 1 == ctx->text_len) vga_putchar('\n');
            }
        }
        vga_set_color(VGA_COLOR_WHITE, VGA_COLOR_BLACK);
    }

    free(ctx);

    if (run_after && !check_only) {
        return compasm_exec_file(out_path, quiet);
    }
    return 0;
}

int cmd_compasm(int argc, char **argv, const char *cwd) {
    if (argc < 2) {
        vga_set_color(VGA_COLOR_LIGHT_CYAN, VGA_COLOR_BLACK);
        vga_puts("compasm - Automatic Optimizing x86_64 Assembler & Linker\n");
        vga_set_color(VGA_COLOR_WHITE, VGA_COLOR_BLACK);
        vga_puts("usage: compasm <file.asm> [-r] [-o <out>] [-O0|-O2] [-k] [-d] [-c]\n");
        vga_puts("       compasm -x <program>   (execute compiled DASX binary)\n");
        vga_set_color(VGA_COLOR_LIGHT_GREY, VGA_COLOR_BLACK);
        vga_puts("  -r   compile, optimize, link & execute immediately\n");
        vga_puts("  -o   custom output binary path\n");
        vga_puts("  -O0  disable peephole & branch-relaxation optimizations\n");
        vga_puts("  -O2  full multi-pass optimization (default)\n");
        vga_puts("  -k   keep intermediate .o (DASO) object file on disk\n");
        vga_puts("  -d   dump generated x86_64 machine code bytes\n");
        vga_puts("  -c   syntax & semantic check only (no output written)\n");
        vga_set_color(VGA_COLOR_WHITE, VGA_COLOR_BLACK);
        return 1;
    }

    const char *src_arg = NULL;
    const char *out_arg = NULL;
    int opt_level = 2;
    int keep_obj = 0;
    int dump_hex = 0;
    int check_only = 0;
    int run_after = 0;
    int exec_only = 0;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-r") == 0 || strcmp(argv[i], "--run") == 0) {
            run_after = 1;
        } else if (strcmp(argv[i], "-O0") == 0) {
            opt_level = 0;
        } else if (strcmp(argv[i], "-O1") == 0) {
            opt_level = 1;
        } else if (strcmp(argv[i], "-O2") == 0 || strcmp(argv[i], "-O3") == 0) {
            opt_level = 2;
        } else if (strcmp(argv[i], "-k") == 0 || strcmp(argv[i], "--keep-obj") == 0) {
            keep_obj = 1;
        } else if (strcmp(argv[i], "-d") == 0 || strcmp(argv[i], "--dump") == 0) {
            dump_hex = 1;
        } else if (strcmp(argv[i], "-c") == 0 || strcmp(argv[i], "--check") == 0) {
            check_only = 1;
        } else if (strcmp(argv[i], "-x") == 0 || strcmp(argv[i], "--exec") == 0) {
            exec_only = 1;
        } else if (strcmp(argv[i], "-o") == 0) {
            if (i + 1 >= argc) {
                vga_puts("compasm: missing output path after -o\n");
                sound_err_beep();
                return 1;
            }
            out_arg = argv[++i];
        } else if (argv[i][0] != '-') {
            src_arg = argv[i];
        } else {
            vga_puts("compasm: unknown option: ");
            vga_puts(argv[i]);
            vga_putchar('\n');
            sound_err_beep();
            return 1;
        }
    }

    if (!src_arg) {
        vga_puts("compasm: missing input file\n");
        sound_err_beep();
        return 1;
    }

    char resolved_src[FS_MAX_PATH];
    fs_resolve_path(cwd, src_arg, resolved_src);

    if (exec_only) {
        return compasm_exec_file(resolved_src, 0);
    }

    char resolved_out[FS_MAX_PATH];
    resolved_out[0] = '\0';
    if (out_arg) {
        fs_resolve_path(cwd, out_arg, resolved_out);
    }

    return compasm_compile_file(resolved_src, resolved_out[0] ? resolved_out : NULL,
                                opt_level, keep_obj, dump_hex, check_only, run_after, 0);
}
