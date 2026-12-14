#include "em.h"
#include "compasm.h"
#include "vga.h"
#include "kbd.h"
#include "fs.h"
#include "string.h"
#include "types.h"

/* ============================================================================
 * em: Lightweight Syntax-Highlighting & Error-Aware Full-Screen Text Editor
 * Supports: ASM (.asm/.s), Python (.py), Plain Text (.txt), System Files
 *           (.cfg/.conf/.sys/.map/fstab/etc.), Bash (.sh), Markdown (.md)
 * ============================================================================ */

#define EM_BUF_SIZE     FS_MAX_FILESIZE
#define EM_TEXT_ROWS    23
#define EM_STATUS_ROW   23
#define EM_CMD_ROW      24
#define EM_GUTTER_W     5   /* " 12 |" or "!12 |" */
#define EM_TEXT_COLS    (VGA_WIDTH - EM_GUTTER_W)

#define MODE_EDIT       0
#define MODE_COMMAND    1

enum em_file_type {
    FT_TXT = 0,
    FT_ASM,
    FT_PYTHON,
    FT_SYS,
    FT_BASH,
    FT_MARKDOWN
};

static char buffer[EM_BUF_SIZE];
static size_t buf_len = 0;
static size_t cursor_pos = 0;
static int scroll_line = 0;
static int scroll_col = 0;
static int mode = MODE_EDIT;
static int cur_file_type = FT_TXT;
static int is_dirty = 0;
static char cmd_buf[48];
static size_t cmd_len = 0;
static char msg_buf[80];
static int msg_is_err = 0;
static const char *cur_filename = NULL;

static struct compasm_diag_report live_diag;

/* ============================================================================
 * Syntax Keyword Tables (compact, read-only, zero heap allocation)
 * ============================================================================ */

static const char * const kw_asm_mnem[] = {
    "mov", "lea", "xchg", "movzx", "movsx", "movsxd",
    "add", "sub", "adc", "sbb", "and", "or", "xor", "cmp", "test",
    "inc", "dec", "neg", "not", "mul", "imul", "div", "idiv",
    "rol", "ror", "shl", "sal", "shr", "sar",
    "push", "pop", "jmp", "call", "ret", "loop", "nop", "int", "syscall",
    "jo", "jno", "jb", "jc", "jnae", "jae", "jnb", "jnc",
    "je", "jz", "jne", "jnz", "jbe", "jna", "ja", "jnbe",
    "js", "jns", "jp", "jpe", "jnp", "jpo", "jl", "jnge",
    "jge", "jnl", "jle", "jng", "jg", "jnle",
    "rdtsc", "cpuid", "cbw", "cwde", "cdqe", "cqo",
    "clc", "stc", "cld", "std", "cli", "sti", "hlt", "pause",
    "rep", "movsb", "movsw", "stosb", "stosw", "lodsb", "insw", "outsw",
    NULL
};

static const char * const kw_asm_reg[] = {
    "rax", "rbx", "rcx", "rdx", "rsi", "rdi", "rbp", "rsp",
    "r8", "r9", "r10", "r11", "r12", "r13", "r14", "r15",
    "eax", "ebx", "ecx", "edx", "esi", "edi", "ebp", "esp",
    "r8d", "r9d", "r10d", "r11d", "r12d", "r13d", "r14d", "r15d",
    "ax", "bx", "cx", "dx", "si", "di", "bp", "sp",
    "r8w", "r9w", "r10w", "r11w", "r12w", "r13w", "r14w", "r15w",
    "al", "bl", "cl", "dl", "sil", "dil", "bpl", "spl",
    "ah", "bh", "ch", "dh",
    "r8b", "r9b", "r10b", "r11b", "r12b", "r13b", "r14b", "r15b",
    "rip", "eip", "rflags", "eflags", "cr0", "cr2", "cr3", "cr4",
    NULL
};

static const char * const kw_asm_dir[] = {
    "section", "segment", "global", "extern", "bits", "default", "equ",
    "db", "dw", "dd", "dq", "resb", "resw", "resd", "resq", "times",
    "byte", "word", "dword", "qword", "ptr", "rel", "align",
    ".text", ".data", ".rodata", ".bss", ".code", ".global", ".globl",
    ".extern", ".align", ".quad", ".word", ".byte", "%define",
    NULL
};

static const char * const kw_py_kw[] = {
    "and", "as", "assert", "async", "await", "break", "class", "continue",
    "def", "del", "elif", "else", "except", "finally", "for", "from",
    "global", "if", "import", "in", "is", "lambda", "nonlocal", "not",
    "or", "pass", "raise", "return", "try", "while", "with", "yield",
    "match", "case",
    NULL
};

static const char * const kw_py_const[] = {
    "True", "False", "None", "self", "cls",
    NULL
};

static const char * const kw_py_builtin[] = {
    "print", "len", "range", "str", "int", "float", "list", "dict", "set",
    "tuple", "bool", "bytes", "type", "object", "input", "open", "abs",
    "min", "max", "sum", "round", "pow", "enumerate", "zip", "map", "filter",
    "sorted", "reversed", "all", "any", "isinstance", "issubclass", "super",
    "chr", "ord", "hex", "bin", "oct", "id", "dir", "help", "repr", "iter",
    "next", "hasattr", "getattr", "setattr", "Exception", "ValueError",
    "TypeError", "KeyError", "IndexError", "RuntimeError", "OSError",
    NULL
};

static const char * const kw_sys_key[] = {
    "set", "menuentry", "multiboot", "boot", "alias", "export",
    "UUID", "LABEL", "ENTRY", "SECTIONS", "ALIGN", "KEEP",
    "ramfs", "ntfs", "ext4", "tmpfs", "proc", "sysfs",
    NULL
};

static const char * const kw_sys_val[] = {
    "ON", "OFF", "ENABLED", "DISABLED", "TRUE", "FALSE", "DEFAULT",
    "AUTO", "NONE", "YES", "NO", "rw", "ro", "sync", "relatime",
    "flush_ext", "T", "D", "B", "R", "U",
    NULL
};

static const char * const kw_bash_kw[] = {
    "if", "then", "else", "elif", "fi", "case", "esac", "for", "while",
    "until", "do", "done", "in", "function", "echo", "printf", "read",
    "cd", "pwd", "set", "unset", "export", "alias", "source", "exec",
    "exit", "return", "local", "true", "false", "test", "cat", "grep",
    "lsf", "makedir", "touch", "rm", "em", "compasm", "clear", "wdid",
    NULL
};

/* ============================================================================
 * Helpers
 * ============================================================================ */

static int is_dig(char c) { return (c >= '0' && c <= '9'); }
static int is_hex(char c) { return is_dig(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }
static int is_id_c(char c) { return isalpha(c) || is_dig(c) || c == '_'; }

static int str_eq_ci(const char *a, size_t alen, const char *b) {
    size_t i = 0;
    while (i < alen && b[i] != '\0') {
        if (tolower((unsigned char)a[i]) != tolower((unsigned char)b[i])) return 0;
        i++;
    }
    return (i == alen && b[i] == '\0');
}

static int str_eq_cs(const char *a, size_t alen, const char *b) {
    size_t i = 0;
    while (i < alen && b[i] != '\0') {
        if (a[i] != b[i]) return 0;
        i++;
    }
    return (i == alen && b[i] == '\0');
}

static int in_list_ci(const char *tok, size_t len, const char * const *list) {
    for (size_t i = 0; list[i] != NULL; i++) {
        if (str_eq_ci(tok, len, list[i])) return 1;
    }
    return 0;
}

static int in_list_cs(const char *tok, size_t len, const char * const *list) {
    for (size_t i = 0; list[i] != NULL; i++) {
        if (str_eq_cs(tok, len, list[i])) return 1;
    }
    return 0;
}

static int ends_with_ci(const char *s, const char *suffix) {
    size_t slen = strlen(s);
    size_t xlen = strlen(suffix);
    if (slen < xlen) return 0;
    return str_eq_ci(s + slen - xlen, xlen, suffix);
}

static void draw_cell(size_t col, size_t row, char c, uint8_t fg, uint8_t bg) {
    if (col >= VGA_WIDTH || row >= VGA_HEIGHT) return;
    volatile uint16_t *vga = (volatile uint16_t *)0xB8000;
    uint8_t attr = (uint8_t)(fg | (bg << 4));
    vga[row * VGA_WIDTH + col] = (uint16_t)(uint8_t)c | ((uint16_t)attr << 8);
}

static const char *ft_label(int ft) {
    switch (ft) {
        case FT_ASM:      return "ASM";
        case FT_PYTHON:   return "PY";
        case FT_SYS:      return "SYS";
        case FT_BASH:     return "SH";
        case FT_MARKDOWN: return "MD";
        default:          return "TXT";
    }
}

static void detect_file_type(void) {
    cur_file_type = FT_TXT;
    if (!cur_filename) return;

    /* 1. Assembly files (checked first, even in /boot/boot.s!) */
    if (ends_with_ci(cur_filename, ".asm") || ends_with_ci(cur_filename, ".s") ||
        ends_with_ci(cur_filename, ".inc") || ends_with_ci(cur_filename, ".nasm")) {
        cur_file_type = FT_ASM;
        return;
    }

    /* 2. Python files */
    if (ends_with_ci(cur_filename, ".py") || ends_with_ci(cur_filename, ".pyw")) {
        cur_file_type = FT_PYTHON;
        return;
    }

    /* 3. Bash scripts */
    if (ends_with_ci(cur_filename, ".sh") || ends_with_ci(cur_filename, ".bash")) {
        cur_file_type = FT_BASH;
        return;
    }

    /* 4. Markdown */
    if (ends_with_ci(cur_filename, ".md") || ends_with_ci(cur_filename, ".markdown") ||
        strstr(cur_filename, "README") || strstr(cur_filename, "readme") ||
        strstr(cur_filename, "CHANGES") || strstr(cur_filename, "changes")) {
        cur_file_type = FT_MARKDOWN;
        return;
    }

    /* 5. System & Configuration files */
    if (ends_with_ci(cur_filename, ".cfg") || ends_with_ci(cur_filename, ".conf") ||
        ends_with_ci(cur_filename, ".ini") || ends_with_ci(cur_filename, ".sys") ||
        ends_with_ci(cur_filename, ".map") || ends_with_ci(cur_filename, ".ld") ||
        ends_with_ci(cur_filename, ".prf") ||
        strstr(cur_filename, "fstab") || strstr(cur_filename, "os-release") ||
        strstr(cur_filename, "hostname") || strstr(cur_filename, "aliases") ||
        strstr(cur_filename, "motd") ||
        strncmp(cur_filename, "/boot/", 6) == 0 ||
        strncmp(cur_filename, "/krnl/", 6) == 0 ||
        strncmp(cur_filename, "/etc/", 5) == 0 ||
        strncmp(cur_filename, "/shell/", 7) == 0) {
        cur_file_type = FT_SYS;
        return;
    }

    /* 6. Plain text files */
    if (ends_with_ci(cur_filename, ".txt") || ends_with_ci(cur_filename, ".log") ||
        ends_with_ci(cur_filename, ".note")) {
        cur_file_type = FT_TXT;
        return;
    }

    /* 7. Content shebang detection */
    if (buf_len >= 2 && buffer[0] == '#' && buffer[1] == '!') {
        if (strstr(buffer, "python")) { cur_file_type = FT_PYTHON; return; }
        if (strstr(buffer, "bash") || strstr(buffer, "sh")) { cur_file_type = FT_BASH; return; }
    }
}

/* ============================================================================
 * Live Error & Syntax Diagnostics Engine
 * ============================================================================ */

static void diag_add(int line, const char *msg) {
    if (live_diag.error_count >= COMPASM_MAX_ERRORS) return;
    for (int i = 0; i < live_diag.error_count; i++) {
        if (live_diag.errors[i].line == line) return;
    }
    struct compasm_error *e = &live_diag.errors[live_diag.error_count++];
    e->line = line;
    strncpy(e->msg, msg, COMPASM_ERR_MSG_LEN - 1);
    e->msg[COMPASM_ERR_MSG_LEN - 1] = '\0';
}

static const char *get_line_error(int line_1based) {
    for (int i = 0; i < live_diag.error_count; i++) {
        if (live_diag.errors[i].line == line_1based) {
            return live_diag.errors[i].msg;
        }
    }
    return NULL;
}

static void check_python_errors(void) {
    int line = 1;
    size_t pos = 0;
    while (pos <= buf_len) {
        size_t start = pos;
        while (pos < buf_len && buffer[pos] != '\n') pos++;
        size_t len = pos - start;

        /* Trim leading/trailing spaces */
        size_t a = start;
        while (a < start + len && (buffer[a] == ' ' || buffer[a] == '\t')) a++;
        size_t b = start + len;
        while (b > a && (buffer[b - 1] == ' ' || buffer[b - 1] == '\t' || buffer[b - 1] == '\r')) b--;

        if (a < b && buffer[a] != '#') {
            int sq = 0, dq = 0;
            int par = 0, brk = 0, brc = 0;
            size_t code_end = a;
            for (size_t i = a; i < b; i++) {
                char c = buffer[i];
                if (c == '\\' && (sq || dq) && i + 1 < b) { i++; code_end = i + 1; continue; }
                if (c == '\'' && !dq) sq = !sq;
                else if (c == '"' && !sq) dq = !dq;
                else if (!sq && !dq) {
                    if (c == '#') break;
                    if (c == '(') par++; else if (c == ')') par--;
                    else if (c == '[') brk++; else if (c == ']') brk--;
                    else if (c == '{') brc++; else if (c == '}') brc--;
                }
                if (c != ' ' && c != '\t') code_end = i + 1;
            }
            if (sq || dq) {
                diag_add(line, "unterminated string literal");
            } else if (par < 0 || brk < 0 || brc < 0) {
                diag_add(line, "unexpected closing bracket");
            } else if (par > 0 || brk > 0 || brc > 0) {
                diag_add(line, "unclosed bracket on line");
            } else {
                /* Check block keywords requiring trailing ':' */
                size_t wlen = 0;
                while (a + wlen < code_end && is_id_c(buffer[a + wlen])) wlen++;
                static const char * const blk[] = {
                    "def", "class", "if", "elif", "else", "for", "while",
                    "try", "except", "finally", "with", NULL
                };
                if (wlen > 0 && in_list_cs(buffer + a, wlen, blk) &&
                    (a + wlen == code_end || buffer[a + wlen] == ' ' || buffer[a + wlen] == '(' || buffer[a + wlen] == ':')) {
                    if (code_end == a || buffer[code_end - 1] != ':') {
                        diag_add(line, "expected ':' at end of Python block header");
                    }
                }
            }
        }

        if (pos >= buf_len) break;
        pos++;
        line++;
    }
}

static void check_sys_or_bash_errors(void) {
    int line = 1;
    size_t pos = 0;
    int brace_depth = 0;
    int last_open_brace_line = 0;

    while (pos <= buf_len) {
        size_t start = pos;
        while (pos < buf_len && buffer[pos] != '\n') pos++;
        size_t len = pos - start;

        size_t a = start;
        while (a < start + len && (buffer[a] == ' ' || buffer[a] == '\t')) a++;
        size_t b = start + len;
        while (b > a && (buffer[b - 1] == ' ' || buffer[b - 1] == '\t' || buffer[b - 1] == '\r')) b--;

        if (a < b && buffer[a] != '#' && !(cur_file_type == FT_SYS && buffer[a] == ';')) {
            int sq = 0, dq = 0;
            for (size_t i = a; i < b; i++) {
                char c = buffer[i];
                if (c == '\\' && dq && i + 1 < b) { i++; continue; }
                if (c == '\'' && !dq) sq = !sq;
                else if (c == '"' && !sq) dq = !dq;
                else if (!sq && !dq) {
                    if (c == '#') break;
                    if (c == '{') { brace_depth++; last_open_brace_line = line; }
                    else if (c == '}') {
                        brace_depth--;
                        if (brace_depth < 0) {
                            diag_add(line, "unexpected closing '}'");
                            brace_depth = 0;
                        }
                    }
                }
            }
            if (sq || dq) {
                diag_add(line, "unterminated quote");
            } else if (cur_file_type == FT_SYS && buffer[a] == '[' && buffer[b - 1] != ']') {
                diag_add(line, "unclosed section header '[...]'");
            } else if (cur_file_type == FT_SYS && buffer[b - 1] == '=' && b > a + 1) {
                diag_add(line, "missing value after '='");
            }
        }

        if (pos >= buf_len) break;
        pos++;
        line++;
    }
    if (brace_depth > 0 && last_open_brace_line > 0) {
        diag_add(last_open_brace_line, "unclosed '{' block");
    }
}

static void refresh_diagnostics(void) {
    memset(&live_diag, 0, sizeof(live_diag));
    if (cur_file_type == FT_ASM) {
        compasm_check_buffer(cur_filename, buffer, buf_len, &live_diag);
    } else if (cur_file_type == FT_PYTHON) {
        check_python_errors();
    } else if (cur_file_type == FT_SYS || cur_file_type == FT_BASH) {
        check_sys_or_bash_errors();
    }
}

/* ============================================================================
 * Cursor & Line Metrics
 * ============================================================================ */

static int count_total_lines(void) {
    int lines = 1;
    for (size_t i = 0; i < buf_len; i++) {
        if (buffer[i] == '\n') lines++;
    }
    return lines;
}

static void get_cursor_line_col(int *out_line, int *out_col) {
    int line = 0;
    int col = 0;
    for (size_t i = 0; i < cursor_pos && i < buf_len; i++) {
        if (buffer[i] == '\n') {
            line++;
            col = 0;
        } else {
            col++;
        }
    }
    *out_line = line;
    *out_col = col;
}

static void goto_line_1based(int target_line) {
    if (target_line < 1) target_line = 1;
    int line = 1;
    size_t pos = 0;
    while (pos < buf_len && line < target_line) {
        if (buffer[pos] == '\n') line++;
        pos++;
    }
    cursor_pos = pos;
}

static void ensure_cursor_visible(void) {
    int cur_l = 0, cur_c = 0;
    get_cursor_line_col(&cur_l, &cur_c);

    if (cur_l < scroll_line) {
        scroll_line = cur_l;
    } else if (cur_l >= scroll_line + EM_TEXT_ROWS) {
        scroll_line = cur_l - EM_TEXT_ROWS + 1;
    }
    if (scroll_line < 0) scroll_line = 0;

    if (cur_c < scroll_col) {
        scroll_col = cur_c;
    } else if (cur_c >= scroll_col + EM_TEXT_COLS) {
        scroll_col = cur_c - EM_TEXT_COLS + 1;
    }
    if (scroll_col < 0) scroll_col = 0;
}

/* ============================================================================
 * Per-Line Syntax Highlighter (writes fg color array for one line)
 * ============================================================================ */

static void highlight_line(const char *s, size_t len, uint8_t *fg_out, int is_err_line) {
    uint8_t base_fg = VGA_COLOR_WHITE;
    for (size_t i = 0; i < len; i++) fg_out[i] = base_fg;

    /* Helper palette adjusted for readability on red error background */
    uint8_t c_comment  = is_err_line ? VGA_COLOR_LIGHT_GREY  : VGA_COLOR_DARK_GREY;
    uint8_t c_keyword  = is_err_line ? VGA_COLOR_LIGHT_CYAN  : VGA_COLOR_LIGHT_CYAN;
    uint8_t c_reg      = is_err_line ? VGA_COLOR_YELLOW      : VGA_COLOR_YELLOW;
    uint8_t c_dir      = is_err_line ? VGA_COLOR_WHITE       : VGA_COLOR_LIGHT_MAGENTA;
    uint8_t c_string   = is_err_line ? VGA_COLOR_LIGHT_GREEN : VGA_COLOR_LIGHT_GREEN;
    uint8_t c_number   = is_err_line ? VGA_COLOR_YELLOW      : VGA_COLOR_CYAN;
    uint8_t c_label    = is_err_line ? VGA_COLOR_LIGHT_GREEN : VGA_COLOR_LIGHT_GREEN;
    uint8_t c_punct    = is_err_line ? VGA_COLOR_LIGHT_GREY  : VGA_COLOR_LIGHT_GREY;
    uint8_t c_path     = is_err_line ? VGA_COLOR_LIGHT_CYAN  : VGA_COLOR_LIGHT_BLUE;

    /* --- 1. ASSEMBLY --- */
    if (cur_file_type == FT_ASM) {
        size_t i = 0;
        while (i < len) {
            char ch = s[i];
            /* Comments: ; or # or // */
            if (ch == ';' || ch == '#' || (ch == '/' && i + 1 < len && s[i + 1] == '/')) {
                for (; i < len; i++) fg_out[i] = c_comment;
                break;
            }
            /* Strings / chars */
            if (ch == '"' || ch == '\'') {
                char q = ch;
                fg_out[i++] = c_string;
                while (i < len) {
                    if (s[i] == '\\' && i + 1 < len) {
                        fg_out[i++] = c_string;
                        fg_out[i++] = c_string;
                        continue;
                    }
                    fg_out[i] = c_string;
                    if (s[i++] == q) break;
                }
                continue;
            }
            /* Numbers (0x.., 0b.., decimal, 80h) */
            if (is_dig(ch)) {
                size_t st = i;
                if (ch == '0' && i + 1 < len && (s[i + 1] == 'x' || s[i + 1] == 'X')) {
                    i += 2;
                    while (i < len && is_hex(s[i])) i++;
                } else if (ch == '0' && i + 1 < len && (s[i + 1] == 'b' || s[i + 1] == 'B')) {
                    i += 2;
                    while (i < len && (s[i] == '0' || s[i] == '1' || s[i] == '_')) i++;
                } else {
                    while (i < len && is_hex(s[i])) i++;
                    if (i < len && (s[i] == 'h' || s[i] == 'H')) i++;
                }
                for (size_t k = st; k < i; k++) fg_out[k] = c_number;
                continue;
            }
            /* Identifiers / Directives / Registers / Mnemonics / Labels */
            if (isalpha(ch) || ch == '_' || ch == '.' || ch == '%') {
                size_t st = i;
                i++;
                while (i < len && (is_id_c(s[i]) || s[i] == '.')) i++;
                size_t wlen = i - st;
                uint8_t col = VGA_COLOR_WHITE;
                if (i < len && s[i] == ':') {
                    col = c_label;
                    fg_out[i] = c_punct;
                } else if (in_list_ci(s + st, wlen, kw_asm_dir)) {
                    col = c_dir;
                } else if (in_list_ci(s + st, wlen, kw_asm_reg)) {
                    col = c_reg;
                } else if (in_list_ci(s + st, wlen, kw_asm_mnem)) {
                    col = c_keyword;
                }
                for (size_t k = st; k < i; k++) fg_out[k] = col;
                continue;
            }
            if (ch == '[' || ch == ']' || ch == ',' || ch == ':' || ch == '+' || ch == '-' || ch == '*' || ch == '$') {
                fg_out[i] = c_punct;
            }
            i++;
        }
        return;
    }

    /* --- 2. PYTHON --- */
    if (cur_file_type == FT_PYTHON) {
        size_t i = 0;
        while (i < len) {
            char ch = s[i];
            if (ch == '#') {
                for (; i < len; i++) fg_out[i] = c_comment;
                break;
            }
            if (ch == '@') {
                size_t st = i++;
                while (i < len && (is_id_c(s[i]) || s[i] == '.')) i++;
                for (size_t k = st; k < i; k++) fg_out[k] = c_dir;
                continue;
            }
            if (ch == '"' || ch == '\'') {
                char q = ch;
                fg_out[i++] = c_string;
                while (i < len) {
                    if (s[i] == '\\' && i + 1 < len) {
                        fg_out[i++] = c_string;
                        fg_out[i++] = c_string;
                        continue;
                    }
                    fg_out[i] = c_string;
                    if (s[i++] == q) break;
                }
                continue;
            }
            if (is_dig(ch)) {
                size_t st = i++;
                while (i < len && (is_hex(s[i]) || s[i] == 'x' || s[i] == 'X' ||
                                   s[i] == 'b' || s[i] == 'B' || s[i] == '.' || s[i] == '_')) i++;
                for (size_t k = st; k < i; k++) fg_out[k] = c_number;
                continue;
            }
            if (isalpha(ch) || ch == '_') {
                size_t st = i++;
                while (i < len && is_id_c(s[i])) i++;
                size_t wlen = i - st;
                uint8_t col = VGA_COLOR_WHITE;
                if (in_list_cs(s + st, wlen, kw_py_kw)) col = c_keyword;
                else if (in_list_cs(s + st, wlen, kw_py_const)) col = c_dir;
                else if (in_list_cs(s + st, wlen, kw_py_builtin)) col = c_reg;
                else if (i < len && s[i] == '(') col = c_reg; /* function call */
                for (size_t k = st; k < i; k++) fg_out[k] = col;
                continue;
            }
            if (ch == '(' || ch == ')' || ch == '[' || ch == ']' || ch == '{' || ch == '}' ||
                ch == ':' || ch == '=' || ch == ',' || ch == '+' || ch == '-' || ch == '*' || ch == '/') {
                fg_out[i] = c_punct;
            }
            i++;
        }
        return;
    }

    /* --- 3. SYSTEM & CONFIG FILES --- */
    if (cur_file_type == FT_SYS) {
        size_t a = 0;
        while (a < len && (s[a] == ' ' || s[a] == '\t')) a++;
        if (a < len && (s[a] == '#' || s[a] == ';')) {
            for (size_t i = a; i < len; i++) fg_out[i] = c_comment;
            return;
        }
        if (a < len && s[a] == '[') {
            for (size_t i = a; i < len; i++) fg_out[i] = c_dir;
            return;
        }

        /* Find '=' outside quotes to highlight KEY=VALUE pairs */
        int eq_pos = -1;
        {
            int in_q = 0;
            for (size_t i = a; i < len; i++) {
                if (s[i] == '"' || s[i] == '\'') in_q = !in_q;
                else if (!in_q && s[i] == '#') break;
                else if (!in_q && s[i] == '=') { eq_pos = (int)i; break; }
            }
        }

        size_t i = 0;
        while (i < len) {
            char ch = s[i];
            if (ch == '#') {
                for (; i < len; i++) fg_out[i] = c_comment;
                break;
            }
            if (ch == '"' || ch == '\'') {
                char q = ch;
                fg_out[i++] = c_string;
                while (i < len) {
                    fg_out[i] = c_string;
                    if (s[i++] == q) break;
                }
                continue;
            }
            if (ch == '=' || ch == '{' || ch == '}' || ch == ',') {
                fg_out[i++] = (ch == '{' || ch == '}') ? c_dir : c_punct;
                continue;
            }
            /* Paths like /boot/grub.cfg or /ntfs */
            if (ch == '/' && (i == 0 || s[i - 1] == ' ' || s[i - 1] == '\t' || s[i - 1] == '=')) {
                size_t st = i++;
                while (i < len && s[i] != ' ' && s[i] != '\t' && s[i] != '"' && s[i] != ',') i++;
                for (size_t k = st; k < i; k++) fg_out[k] = c_path;
                continue;
            }
            if (is_dig(ch)) {
                size_t st = i++;
                while (i < len && (is_hex(s[i]) || s[i] == 'x' || s[i] == 'X' || s[i] == '.')) i++;
                for (size_t k = st; k < i; k++) fg_out[k] = c_number;
                continue;
            }
            if (isalpha(ch) || ch == '_' || ch == '-') {
                size_t st = i++;
                while (i < len && (is_id_c(s[i]) || s[i] == '-' || s[i] == '.')) i++;
                size_t wlen = i - st;
                uint8_t col = VGA_COLOR_WHITE;
                if (eq_pos >= 0 && (int)i <= eq_pos) {
                    col = c_keyword;
                } else if (in_list_ci(s + st, wlen, kw_sys_key)) {
                    col = c_keyword;
                } else if (in_list_ci(s + st, wlen, kw_sys_val)) {
                    col = c_reg;
                }
                for (size_t k = st; k < i; k++) fg_out[k] = col;
                continue;
            }
            i++;
        }
        return;
    }

    /* --- 4. BASH --- */
    if (cur_file_type == FT_BASH) {
        size_t i = 0;
        while (i < len) {
            char ch = s[i];
            if (ch == '#') {
                uint8_t col = (i == 0 && len > 1 && s[1] == '!') ? c_dir : c_comment;
                for (; i < len; i++) fg_out[i] = col;
                break;
            }
            if (ch == '"' || ch == '\'') {
                char q = ch;
                fg_out[i++] = c_string;
                while (i < len) {
                    fg_out[i] = c_string;
                    if (s[i++] == q) break;
                }
                continue;
            }
            if (ch == '$') {
                size_t st = i++;
                while (i < len && (is_id_c(s[i]) || s[i] == '{' || s[i] == '}')) i++;
                for (size_t k = st; k < i; k++) fg_out[k] = c_reg;
                continue;
            }
            if (isalpha(ch) || ch == '_') {
                size_t st = i++;
                while (i < len && (is_id_c(s[i]) || s[i] == '-')) i++;
                size_t wlen = i - st;
                uint8_t col = in_list_cs(s + st, wlen, kw_bash_kw) ? c_keyword : VGA_COLOR_WHITE;
                for (size_t k = st; k < i; k++) fg_out[k] = col;
                continue;
            }
            i++;
        }
        return;
    }

    /* --- 5. MARKDOWN --- */
    if (cur_file_type == FT_MARKDOWN) {
        size_t a = 0;
        while (a < len && s[a] == ' ') a++;
        if (a < len && s[a] == '#') {
            for (size_t i = a; i < len; i++) fg_out[i] = c_keyword;
            return;
        }
        if (a < len && s[a] == '>') {
            for (size_t i = a; i < len; i++) fg_out[i] = c_string;
            return;
        }
        if (a + 1 < len && (s[a] == '-' || s[a] == '*') && s[a + 1] == ' ') {
            fg_out[a] = c_reg;
        }
        size_t i = 0;
        while (i < len) {
            if (s[i] == '`') {
                fg_out[i++] = c_reg;
                while (i < len && s[i] != '`') fg_out[i++] = c_reg;
                if (i < len) fg_out[i++] = c_reg;
                continue;
            }
            if (s[i] == '*' && i + 1 < len && s[i + 1] == '*') {
                fg_out[i++] = c_dir; fg_out[i++] = c_dir;
                while (i + 1 < len && !(s[i] == '*' && s[i + 1] == '*')) fg_out[i++] = c_dir;
                if (i + 1 < len) { fg_out[i++] = c_dir; fg_out[i++] = c_dir; }
                continue;
            }
            i++;
        }
        return;
    }

    /* --- 6. PLAIN TEXT (.txt / .log / generic) --- */
    {
        size_t a = 0;
        while (a < len && (s[a] == ' ' || s[a] == '\t')) a++;
        /* Divider lines (=== or ---) */
        if (a + 2 < len && ((s[a] == '=' && s[a + 1] == '=' && s[a + 2] == '=') ||
                            (s[a] == '-' && s[a + 1] == '-' && s[a + 2] == '-'))) {
            for (size_t i = a; i < len; i++) fg_out[i] = c_comment;
            return;
        }
        /* Comment lines (# or //) */
        if (a < len && (s[a] == '#' || (s[a] == '/' && a + 1 < len && s[a + 1] == '/'))) {
            for (size_t i = a; i < len; i++) fg_out[i] = c_comment;
            return;
        }
        /* Section heading: ALL-CAPS line or short line ending with ':' */
        if (a < len && isalpha(s[a])) {
            int has_alpha = 0, has_lower = 0;
            for (size_t i = a; i < len; i++) {
                if (s[i] >= 'a' && s[i] <= 'z') has_lower = 1;
                if (isalpha(s[i])) has_alpha = 1;
            }
            if ((has_alpha && !has_lower && len - a >= 3) ||
                (len > a + 2 && s[len - 1] == ':' && len - a <= 40)) {
                for (size_t i = a; i < len; i++) fg_out[i] = c_keyword;
                return;
            }
        }
        /* Bullet / numbered list prefix */
        if (a + 1 < len && (s[a] == '-' || s[a] == '*' || s[a] == '+') && s[a + 1] == ' ') {
            fg_out[a] = c_reg;
        }
        size_t i = 0;
        while (i < len) {
            char ch = s[i];
            if (ch == '"' || ch == '\'') {
                char q = ch;
                fg_out[i++] = c_string;
                while (i < len) {
                    fg_out[i] = c_string;
                    if (s[i++] == q) break;
                }
                continue;
            }
            if (ch == '/' && (i == 0 || s[i - 1] == ' ' || s[i - 1] == '\t')) {
                size_t st = i++;
                while (i < len && s[i] != ' ' && s[i] != '\t') i++;
                for (size_t k = st; k < i; k++) fg_out[k] = c_path;
                continue;
            }
            if (is_dig(ch)) {
                size_t st = i++;
                while (i < len && (is_hex(s[i]) || s[i] == 'x' || s[i] == 'X' ||
                                   s[i] == '.' || s[i] == '%' || s[i] == ':' || s[i] == '-')) i++;
                for (size_t k = st; k < i; k++) fg_out[k] = c_number;
                continue;
            }
            if (isalpha(ch) || ch == '_') {
                size_t st = i++;
                while (i < len && is_id_c(s[i])) i++;
                size_t wlen = i - st;
                uint8_t col = VGA_COLOR_WHITE;
                if (str_eq_cs(s + st, wlen, "OK") || str_eq_cs(s + st, wlen, "DONE") ||
                    str_eq_cs(s + st, wlen, "PASS") || str_eq_cs(s + st, wlen, "TIP") ||
                    str_eq_cs(s + st, wlen, "NOTE")) {
                    col = c_string;
                } else if (str_eq_cs(s + st, wlen, "TODO") || str_eq_cs(s + st, wlen, "FIXME") ||
                           str_eq_cs(s + st, wlen, "IMPORTANT") || str_eq_cs(s + st, wlen, "INFO")) {
                    col = c_reg;
                } else if (str_eq_cs(s + st, wlen, "ERROR") || str_eq_cs(s + st, wlen, "FAIL") ||
                           str_eq_cs(s + st, wlen, "WARN") || str_eq_cs(s + st, wlen, "WARNING") ||
                           str_eq_cs(s + st, wlen, "BUG")) {
                    col = VGA_COLOR_LIGHT_RED;
                }
                for (size_t k = st; k < i; k++) fg_out[k] = col;
                continue;
            }
            i++;
        }
    }
}

/* ============================================================================
 * Renderer (Direct 80x25 VGA Buffer, Zero Flicker)
 * ============================================================================ */

static void draw_gutter(size_t row, int line_1based, int is_cur_line, int is_err_line) {
    uint8_t bg = is_err_line ? VGA_COLOR_RED : VGA_COLOR_BLACK;
    uint8_t fg_num = is_err_line ? VGA_COLOR_WHITE
                                 : (is_cur_line ? VGA_COLOR_YELLOW : VGA_COLOR_DARK_GREY);
    uint8_t fg_sep = is_err_line ? VGA_COLOR_YELLOW
                                 : (is_cur_line ? VGA_COLOR_LIGHT_CYAN : VGA_COLOR_DARK_GREY);

    char num[8];
    itoa(line_1based, num);
    size_t nlen = strlen(num);

    draw_cell(0, row, is_err_line ? '!' : ' ',
              is_err_line ? VGA_COLOR_YELLOW : fg_num, bg);

    /* Right-align up to 3 digits in cols 1..3 */
    for (size_t c = 1; c <= 3; c++) {
        size_t pad = (nlen < 3) ? (3 - nlen) : 0;
        size_t idx = c - 1;
        char ch = (idx >= pad && (idx - pad) < nlen) ? num[idx - pad] : ' ';
        draw_cell(c, row, ch, fg_num, bg);
    }
    draw_cell(4, row, '|', fg_sep, bg);
}

static void em_render(void) {
    ensure_cursor_visible();

    int cur_l = 0, cur_c = 0;
    get_cursor_line_col(&cur_l, &cur_c);
    int total_lines = count_total_lines();

    /* Advance to scroll_line in buffer */
    size_t pos = 0;
    int line_idx = 0;
    while (pos < buf_len && line_idx < scroll_line) {
        if (buffer[pos] == '\n') line_idx++;
        pos++;
    }

    static uint8_t line_fg[256];

    for (size_t row = 0; row < EM_TEXT_ROWS; row++) {
        int cur_line_num = scroll_line + (int)row + 1;
        if (cur_line_num > total_lines) {
            /* Past EOF row */
            draw_cell(0, row, ' ', VGA_COLOR_DARK_GREY, VGA_COLOR_BLACK);
            draw_cell(1, row, ' ', VGA_COLOR_DARK_GREY, VGA_COLOR_BLACK);
            draw_cell(2, row, '~', VGA_COLOR_DARK_GREY, VGA_COLOR_BLACK);
            draw_cell(3, row, ' ', VGA_COLOR_DARK_GREY, VGA_COLOR_BLACK);
            draw_cell(4, row, '|', VGA_COLOR_DARK_GREY, VGA_COLOR_BLACK);
            for (size_t col = EM_GUTTER_W; col < VGA_WIDTH; col++) {
                draw_cell(col, row, ' ', VGA_COLOR_WHITE, VGA_COLOR_BLACK);
            }
            continue;
        }

        size_t line_start = pos;
        while (pos < buf_len && buffer[pos] != '\n') pos++;
        size_t line_len = pos - line_start;
        if (pos < buf_len && buffer[pos] == '\n') pos++;

        const char *err_msg = get_line_error(cur_line_num);
        int is_err = (err_msg != NULL);
        int is_cur = ((int)row == (cur_l - scroll_line));
        uint8_t row_bg = is_err ? VGA_COLOR_RED : VGA_COLOR_BLACK;

        draw_gutter(row, cur_line_num, is_cur, is_err);

        size_t hl_len = (line_len < sizeof(line_fg)) ? line_len : sizeof(line_fg);
        highlight_line(buffer + line_start, hl_len, line_fg, is_err);

        for (size_t c = 0; c < EM_TEXT_COLS; c++) {
            size_t src_col = (size_t)scroll_col + c;
            if (src_col < line_len) {
                char ch = buffer[line_start + src_col];
                uint8_t fg = (src_col < hl_len) ? line_fg[src_col] : VGA_COLOR_WHITE;
                draw_cell(EM_GUTTER_W + c, row, ch, fg, row_bg);
            } else {
                draw_cell(EM_GUTTER_W + c, row, ' ', VGA_COLOR_WHITE, row_bg);
            }
        }
    }

    /* --- Status Bar (Row 23) --- */
    for (size_t col = 0; col < VGA_WIDTH; col++) {
        draw_cell(col, EM_STATUS_ROW, ' ', VGA_COLOR_WHITE, VGA_COLOR_BLUE);
    }

    char status[84];
    char num[16];
    status[0] = '\0';
    strcat(status, mode == MODE_COMMAND ? "[CMD:" : "[");
    strcat(status, ft_label(cur_file_type));
    strcat(status, "] ");
    if (is_dirty) strcat(status, "*");
    if (cur_filename) {
        size_t fl = strlen(cur_filename);
        const char *short_fn = (fl > 24) ? (cur_filename + fl - 24) : cur_filename;
        strcat(status, short_fn);
    }
    strcat(status, " | L");
    itoa(cur_l + 1, num); strcat(status, num);
    strcat(status, "/");
    itoa(total_lines, num); strcat(status, num);
    strcat(status, " C");
    itoa(cur_c + 1, num); strcat(status, num);
    strcat(status, " | ");
    itoa((int)buf_len, num); strcat(status, num);
    strcat(status, "B");

    for (size_t col = 0; status[col] && col < VGA_WIDTH - 14; col++) {
        draw_cell(col, EM_STATUS_ROW, status[col], VGA_COLOR_WHITE, VGA_COLOR_BLUE);
    }

    /* Right-side status badge: ERR:N or OK */
    char badge[18];
    badge[0] = '\0';
    uint8_t b_fg = VGA_COLOR_LIGHT_GREEN;
    uint8_t b_bg = VGA_COLOR_BLUE;
    if (live_diag.error_count > 0) {
        strcat(badge, " ERR:");
        itoa(live_diag.error_count, num);
        strcat(badge, num);
        strcat(badge, " ");
        b_fg = VGA_COLOR_YELLOW;
        b_bg = VGA_COLOR_RED;
    } else if (cur_file_type == FT_ASM || cur_file_type == FT_PYTHON || cur_file_type == FT_SYS) {
        strcat(badge, " [OK] ");
        b_fg = VGA_COLOR_LIGHT_GREEN;
        b_bg = VGA_COLOR_BLUE;
    }
    size_t blen = strlen(badge);
    if (blen > 0 && blen < VGA_WIDTH) {
        size_t start_c = VGA_WIDTH - blen;
        for (size_t k = 0; k < blen; k++) {
            draw_cell(start_c + k, EM_STATUS_ROW, badge[k], b_fg, b_bg);
        }
    }

    /* --- Command / Diagnostic / Hint Bar (Row 24) --- */
    for (size_t col = 0; col < VGA_WIDTH; col++) {
        draw_cell(col, EM_CMD_ROW, ' ', VGA_COLOR_WHITE, VGA_COLOR_BLACK);
    }

    if (mode == MODE_COMMAND) {
        draw_cell(0, EM_CMD_ROW, ';', VGA_COLOR_LIGHT_CYAN, VGA_COLOR_BLACK);
        for (size_t col = 0; col < cmd_len && col < VGA_WIDTH - 1; col++) {
            draw_cell(col + 1, EM_CMD_ROW, cmd_buf[col], VGA_COLOR_WHITE, VGA_COLOR_BLACK);
        }
        vga_update_cursor((int)cmd_len + 1, EM_CMD_ROW);
    } else {
        const char *cur_err = get_line_error(cur_l + 1);
        if (cur_err != NULL && msg_buf[0] == '\0') {
            char ebar[80];
            ebar[0] = '\0';
            strcat(ebar, " ! Line ");
            itoa(cur_l + 1, num); strcat(ebar, num);
            strcat(ebar, " error: ");
            strncat(ebar, cur_err, sizeof(ebar) - strlen(ebar) - 1);
            for (size_t col = 0; col < VGA_WIDTH; col++) {
                char ch = (col < strlen(ebar)) ? ebar[col] : ' ';
                draw_cell(col, EM_CMD_ROW, ch, VGA_COLOR_YELLOW, VGA_COLOR_RED);
            }
        } else if (msg_buf[0] != '\0') {
            uint8_t mfg = msg_is_err ? VGA_COLOR_LIGHT_RED : VGA_COLOR_LIGHT_CYAN;
            for (size_t col = 0; msg_buf[col] && col < VGA_WIDTH; col++) {
                draw_cell(col, EM_CMD_ROW, msg_buf[col], mfg, VGA_COLOR_BLACK);
            }
        } else {
            const char *hint = (cur_file_type == FT_ASM)
                ? "Alt:cmd | ;s Save | ;wsc Exit | ;c Build | ;r Run | ;e NextErr | ;h Help"
                : "Alt:cmd | ;s Save | ;wsc Exit | ;q Quit | ;e NextErr | ;f Find | ;h Help";
            for (size_t col = 0; hint[col] && col < VGA_WIDTH; col++) {
                draw_cell(col, EM_CMD_ROW, hint[col], VGA_COLOR_LIGHT_GREY, VGA_COLOR_BLACK);
            }
        }

        int scr_r = cur_l - scroll_line;
        int scr_c = EM_GUTTER_W + (cur_c - scroll_col);
        if (scr_r < 0) scr_r = 0;
        if (scr_r >= EM_TEXT_ROWS) scr_r = EM_TEXT_ROWS - 1;
        if (scr_c < EM_GUTTER_W) scr_c = EM_GUTTER_W;
        if (scr_c >= VGA_WIDTH) scr_c = VGA_WIDTH - 1;
        vga_update_cursor(scr_c, scr_r);
    }
}

/* ============================================================================
 * Editor Actions & Command Implementations
 * ============================================================================ */

static void set_msg(const char *m, int is_err) {
    strncpy(msg_buf, m, sizeof(msg_buf) - 1);
    msg_buf[sizeof(msg_buf) - 1] = '\0';
    msg_is_err = is_err;
}

static int em_save(void) {
    if (!fs_find(cur_filename)) {
        if (fs_create(cur_filename) != 0) {
            set_msg("error: cannot create file (filesystem full?)", 1);
            return -1;
        }
    }
    if (fs_write(cur_filename, buffer, buf_len) != 0) {
        set_msg("error: write failed", 1);
        return -1;
    }
    fs_log_change("EDITED", "root", cur_filename);
    is_dirty = 0;
    char num[16];
    msg_buf[0] = '\0';
    strcat(msg_buf, "Saved ");
    strcat(msg_buf, cur_filename);
    strcat(msg_buf, " (");
    itoa((int)buf_len, num);
    strcat(msg_buf, num);
    strcat(msg_buf, " B)");
    msg_is_err = 0;
    return 0;
}

static void em_jump_next_error(void) {
    refresh_diagnostics();
    if (live_diag.error_count == 0) {
        set_msg("No errors found!", 0);
        return;
    }
    int cur_l = 0, cur_c = 0;
    get_cursor_line_col(&cur_l, &cur_c);
    int cur_1 = cur_l + 1;

    int chosen = 0;
    for (int i = 0; i < live_diag.error_count; i++) {
        if (live_diag.errors[i].line > cur_1) {
            chosen = i;
            break;
        }
    }
    goto_line_1based(live_diag.errors[chosen].line);
    msg_buf[0] = '\0'; /* Let row 24 show the highlighted red error banner! */
}

static void em_delete_current_line(void) {
    size_t start = cursor_pos;
    while (start > 0 && buffer[start - 1] != '\n') start--;
    size_t end = cursor_pos;
    while (end < buf_len && buffer[end] != '\n') end++;
    if (end < buf_len && buffer[end] == '\n') end++;
    size_t del_len = end - start;
    if (del_len == 0) return;

    for (size_t k = start; k + del_len < buf_len; k++) {
        buffer[k] = buffer[k + del_len];
    }
    buf_len -= del_len;
    buffer[buf_len] = '\0';
    cursor_pos = (start <= buf_len) ? start : buf_len;
    is_dirty = 1;
    refresh_diagnostics();
    set_msg("Line deleted", 0);
}

static void em_find_text(const char *needle) {
    if (!needle || needle[0] == '\0') {
        set_msg("usage: ;f <text>", 1);
        return;
    }
    size_t nlen = strlen(needle);
    size_t start = (cursor_pos < buf_len) ? cursor_pos + 1 : 0;
    for (size_t pass = 0; pass < 2; pass++) {
        size_t from = (pass == 0) ? start : 0;
        size_t to   = (pass == 0) ? buf_len : start;
        for (size_t i = from; i + nlen <= to; i++) {
            if (strncmp(buffer + i, needle, nlen) == 0) {
                cursor_pos = i;
                set_msg(pass == 0 ? "Match found" : "Match found (wrapped)", 0);
                return;
            }
        }
    }
    set_msg("Pattern not found", 1);
}

static void em_show_help_modal(void) {
    for (int r = 2; r <= 21; r++) {
        for (int c = 6; c <= 73; c++) {
            char ch = ' ';
            uint8_t fg = VGA_COLOR_WHITE;
            uint8_t bg = VGA_COLOR_BLUE;
            if (r == 2 || r == 21) { ch = '-'; fg = VGA_COLOR_LIGHT_CYAN; }
            else if (c == 6 || c == 73) { ch = '|'; fg = VGA_COLOR_LIGHT_CYAN; }
            draw_cell(c, r, ch, fg, bg);
        }
    }
    static const char * const lines[] = {
        "         em - Lightweight Syntax & Error-Aware Editor",
        "",
        " NAVIGATION:  Arrows, Home/End, PgUp/PgDn, Mouse Wheel, Tab (4 sp)",
        " AUTO-INDENT: Enter preserves indent (+4 spaces after ':' in ASM/PY)",
        " ERROR LINES: Highlighted in RED with '!' in the line gutter",
        "",
        " COMMAND MODE (Press Left Alt, then type command + Enter):",
        "   ;s           Save file           ;wsc / ;wq   Save & exit",
        "   ;q           Quit (safe check)   ;q!          Force quit",
        "   ;c / ;build  Compile ASM file    ;r / ;run    Compile & run ASM",
        "   ;e / ;-m     Jump to next error  ;g <N>       Go to line N",
        "   ;f <text>    Find text           ;dd          Delete current line",
        "   ;ft <mode>   Switch syntax (asm, py, txt, sys, sh, md)",
        "",
        " SYNTAX MODES: ASM, Python, Plain Text (.txt), System (.cfg/.sys),",
        "               Bash (.sh), Markdown (.md)",
        "",
        "                [ Press any key to return to editor ]"
    };
    for (size_t i = 0; i < sizeof(lines) / sizeof(lines[0]); i++) {
        uint8_t fg = (i == 0) ? VGA_COLOR_YELLOW :
                     (i == 17) ? VGA_COLOR_LIGHT_GREEN : VGA_COLOR_WHITE;
        for (size_t c = 0; lines[i][c] && 8 + c < 72; c++) {
            draw_cell(8 + c, 3 + i, lines[i][c], fg, VGA_COLOR_BLUE);
        }
    }
    vga_update_cursor(40, 20);
    kbd_getchar();
}

static void em_build_or_run(int run_after) {
    if (em_save() != 0) return;
    refresh_diagnostics();

    if (cur_file_type != FT_ASM) {
        set_msg("Build/Run is for ASM files (.asm/.s) - use ;ft asm to switch", 1);
        return;
    }

    if (live_diag.error_count > 0) {
        goto_line_1based(live_diag.errors[0].line);
        msg_buf[0] = '\0';
        return;
    }

    if (!run_after) {
        int res = compasm_compile_file(cur_filename, NULL, 2, 0, 0, 0, 0, 1);
        if (res == 0) {
            set_msg("compasm: built & optimized (-O2) successfully! Use ;r to run.", 0);
        } else {
            refresh_diagnostics();
            if (live_diag.error_count > 0) {
                goto_line_1based(live_diag.errors[0].line);
                msg_buf[0] = '\0';
            } else {
                set_msg("compasm: build failed", 1);
            }
        }
        return;
    }

    /* Full screen compile + execute, then pause before returning to editor */
    vga_clear();
    vga_set_color(VGA_COLOR_LIGHT_CYAN, VGA_COLOR_BLACK);
    vga_puts("=== em: compasm build & run ===\n");
    vga_set_color(VGA_COLOR_WHITE, VGA_COLOR_BLACK);
    compasm_compile_file(cur_filename, NULL, 2, 0, 0, 0, 1, 0);
    vga_set_color(VGA_COLOR_YELLOW, VGA_COLOR_BLACK);
    vga_puts("\n[Press any key to return to em...]");
    vga_set_color(VGA_COLOR_WHITE, VGA_COLOR_BLACK);
    kbd_getchar();
    refresh_diagnostics();
    set_msg("Returned from program execution", 0);
}

static int execute_em_command(void) {
    cmd_buf[cmd_len] = '\0';
    const char *cmd = cmd_buf;
    if (cmd[0] == ';') cmd++;
    while (*cmd == ' ') cmd++;

    if (strcmp(cmd, "q!") == 0) {
        return 1;
    } else if (strcmp(cmd, "q") == 0) {
        if (is_dirty) {
            set_msg("Unsaved changes! Use ;q! to force quit or ;wsc to save & quit", 1);
        } else {
            return 1;
        }
    } else if (strcmp(cmd, "s") == 0 || strcmp(cmd, "w") == 0) {
        em_save();
    } else if (strcmp(cmd, "wsc") == 0 || strcmp(cmd, "wq") == 0) {
        if (em_save() == 0) return 1;
    } else if (strcmp(cmd, "-m") == 0 || strcmp(cmd, "e") == 0 || strcmp(cmd, "err") == 0) {
        em_jump_next_error();
    } else if (strcmp(cmd, "c") == 0 || strcmp(cmd, "build") == 0) {
        em_build_or_run(0);
    } else if (strcmp(cmd, "r") == 0 || strcmp(cmd, "run") == 0) {
        em_build_or_run(1);
    } else if (strcmp(cmd, "dd") == 0) {
        em_delete_current_line();
    } else if (strcmp(cmd, "h") == 0 || strcmp(cmd, "help") == 0) {
        em_show_help_modal();
    } else if (strncmp(cmd, "g ", 2) == 0) {
        int ln = 0;
        const char *p = cmd + 2;
        while (*p == ' ') p++;
        while (is_dig(*p)) { ln = ln * 10 + (*p - '0'); p++; }
        if (ln > 0) {
            goto_line_1based(ln);
            set_msg("Jumped to line", 0);
        } else {
            set_msg("usage: ;g <line_number>", 1);
        }
    } else if (strncmp(cmd, "f ", 2) == 0) {
        em_find_text(cmd + 2);
    } else if (strncmp(cmd, "ft ", 3) == 0) {
        const char *ft = cmd + 3;
        while (*ft == ' ') ft++;
        if (strcmp(ft, "asm") == 0) cur_file_type = FT_ASM;
        else if (strcmp(ft, "py") == 0 || strcmp(ft, "python") == 0) cur_file_type = FT_PYTHON;
        else if (strcmp(ft, "txt") == 0) cur_file_type = FT_TXT;
        else if (strcmp(ft, "sys") == 0) cur_file_type = FT_SYS;
        else if (strcmp(ft, "sh") == 0 || strcmp(ft, "bash") == 0) cur_file_type = FT_BASH;
        else if (strcmp(ft, "md") == 0) cur_file_type = FT_MARKDOWN;
        else { set_msg("modes: asm, py, txt, sys, sh, md", 1); mode = MODE_EDIT; cmd_len = 0; return 0; }
        refresh_diagnostics();
        set_msg("Syntax mode updated", 0);
    } else {
        char ub[80];
        strcpy(ub, "Unknown command: ;");
        strncat(ub, cmd, sizeof(ub) - strlen(ub) - 1);
        strcat(ub, " (try ;h)");
        set_msg(ub, 1);
    }

    mode = MODE_EDIT;
    cmd_len = 0;
    return 0;
}

/* ============================================================================
 * Cursor Movement & Text Editing
 * ============================================================================ */

static void em_move_left(void) {
    if (cursor_pos > 0) cursor_pos--;
}

static void em_move_right(void) {
    if (cursor_pos < buf_len) cursor_pos++;
}

static void em_move_up(void) {
    size_t p = cursor_pos;
    while (p > 0 && buffer[p - 1] != '\n') p--;
    if (p > 0) {
        size_t prev_end = p - 1;
        size_t prev_start = prev_end;
        while (prev_start > 0 && buffer[prev_start - 1] != '\n') prev_start--;
        size_t col_off = cursor_pos - p;
        size_t prev_len = prev_end - prev_start;
        if (col_off > prev_len) col_off = prev_len;
        cursor_pos = prev_start + col_off;
    }
}

static void em_move_down(void) {
    size_t p = cursor_pos;
    while (p < buf_len && buffer[p] != '\n') p++;
    if (p < buf_len) {
        size_t line_start = cursor_pos;
        while (line_start > 0 && buffer[line_start - 1] != '\n') line_start--;
        size_t col_off = cursor_pos - line_start;
        size_t next_start = p + 1;
        size_t next_end = next_start;
        while (next_end < buf_len && buffer[next_end] != '\n') next_end++;
        size_t next_len = next_end - next_start;
        if (col_off > next_len) col_off = next_len;
        cursor_pos = next_start + col_off;
    }
}

static void em_move_home(void) {
    while (cursor_pos > 0 && buffer[cursor_pos - 1] != '\n') cursor_pos--;
}

static void em_move_end(void) {
    while (cursor_pos < buf_len && buffer[cursor_pos] != '\n') cursor_pos++;
}

static void em_move_lines(int delta) {
    if (delta < 0) {
        for (int i = 0; i < -delta; i++) em_move_up();
    } else {
        for (int i = 0; i < delta; i++) em_move_down();
    }
}

static void em_delete_char(void) {
    if (cursor_pos < buf_len) {
        for (size_t k = cursor_pos; k < buf_len - 1; k++) buffer[k] = buffer[k + 1];
        buf_len--;
        buffer[buf_len] = '\0';
        is_dirty = 1;
        refresh_diagnostics();
    }
}

static void em_backspace(void) {
    if (cursor_pos > 0) {
        for (size_t k = cursor_pos - 1; k < buf_len - 1; k++) buffer[k] = buffer[k + 1];
        buf_len--;
        cursor_pos--;
        buffer[buf_len] = '\0';
        is_dirty = 1;
        refresh_diagnostics();
    }
}

static void em_insert_raw(char c) {
    if (buf_len < EM_BUF_SIZE - 1) {
        for (size_t k = buf_len; k > cursor_pos; k--) buffer[k] = buffer[k - 1];
        buffer[cursor_pos] = c;
        buf_len++;
        cursor_pos++;
        buffer[buf_len] = '\0';
        is_dirty = 1;
    }
}

static void em_insert_char(char c) {
    em_insert_raw(c);
    refresh_diagnostics();
}

static void em_insert_newline_autoindent(void) {
    /* Measure leading spaces of current line */
    size_t lstart = cursor_pos;
    while (lstart > 0 && buffer[lstart - 1] != '\n') lstart--;
    size_t indent = 0;
    while (lstart + indent < cursor_pos && buffer[lstart + indent] == ' ') indent++;

    /* Extra 4 spaces after ':' in Python or ASM label lines */
    int extra = 0;
    if ((cur_file_type == FT_PYTHON || cur_file_type == FT_ASM) && cursor_pos > lstart) {
        size_t p = cursor_pos;
        while (p > lstart && buffer[p - 1] == ' ') p--;
        if (p > lstart && buffer[p - 1] == ':') extra = 4;
    }

    em_insert_raw('\n');
    size_t total = indent + (size_t)extra;
    if (total > 24) total = 24;
    for (size_t i = 0; i < total; i++) {
        em_insert_raw(' ');
    }
    refresh_diagnostics();
}

/* ============================================================================
 * System File Protection Dialog
 * ============================================================================ */

int em_confirm_system_file(const char *filename) {
    if (!fs_is_system(filename)) {
        return 1;
    }

    int selected = 1; /* Default to safe [ EXIT ] */

    while (1) {
        vga_clear();

        for (int r = 4; r <= 18; r++) {
            for (int c = 8; c <= 72; c++) {
                char ch = ' ';
                uint8_t fg = VGA_COLOR_WHITE;
                uint8_t bg = VGA_COLOR_BLUE;
                if (r == 4 || r == 18) { ch = '-'; fg = VGA_COLOR_LIGHT_CYAN; }
                else if (c == 8 || c == 72) { ch = '|'; fg = VGA_COLOR_LIGHT_CYAN; }
                draw_cell(c, r, ch, fg, bg);
            }
        }

        const char *title = "[!] WARNING: CRITICAL SYSTEM FILE [!]";
        int tlen = (int)strlen(title);
        for (int i = 0; i < tlen; i++) {
            draw_cell(40 - tlen / 2 + i, 5, title[i], VGA_COLOR_YELLOW, VGA_COLOR_BLUE);
        }

        const char *line1 = "You are attempting to open a vital system file:";
        const char *line3 = "Modifying this file may cause severe system instability,";
        const char *line4 = "kernel panics, or prevent dismasmOS from booting!";
        const char *line5 = "Please think twice and ensure you understand the risks.";
        const char *line6 = "Are you sure you want to proceed?";

        for (int i = 0; line1[i]; i++) draw_cell(12 + i, 7, line1[i], VGA_COLOR_WHITE, VGA_COLOR_BLUE);
        for (int i = 0; filename[i] && i < 56; i++) {
            draw_cell(14 + i, 8, filename[i], VGA_COLOR_YELLOW, VGA_COLOR_BLUE);
        }
        for (int i = 0; line3[i]; i++) draw_cell(12 + i, 10, line3[i], VGA_COLOR_LIGHT_RED, VGA_COLOR_BLUE);
        for (int i = 0; line4[i]; i++) draw_cell(12 + i, 11, line4[i], VGA_COLOR_LIGHT_RED, VGA_COLOR_BLUE);
        for (int i = 0; line5[i]; i++) draw_cell(12 + i, 13, line5[i], VGA_COLOR_LIGHT_GREY, VGA_COLOR_BLUE);
        for (int i = 0; line6[i]; i++) draw_cell(12 + i, 14, line6[i], VGA_COLOR_WHITE, VGA_COLOR_BLUE);

        uint8_t ok_fg = (selected == 0) ? VGA_COLOR_BLACK : VGA_COLOR_WHITE;
        uint8_t ok_bg = (selected == 0) ? VGA_COLOR_LIGHT_GREEN : VGA_COLOR_DARK_GREY;
        const char *ok_str = "   [ OK ]   ";
        for (int i = 0; ok_str[i]; i++) draw_cell(22 + i, 16, ok_str[i], ok_fg, ok_bg);

        uint8_t ex_fg = (selected == 1) ? VGA_COLOR_WHITE : VGA_COLOR_LIGHT_GREY;
        uint8_t ex_bg = (selected == 1) ? VGA_COLOR_RED : VGA_COLOR_DARK_GREY;
        const char *ex_str = "  [ EXIT ]  ";
        for (int i = 0; ex_str[i]; i++) draw_cell(44 + i, 16, ex_str[i], ex_fg, ex_bg);

        vga_update_cursor(selected == 0 ? 27 : 49, 16);

        int key = kbd_getchar();
        if (key == KEY_LEFT) selected = 0;
        else if (key == KEY_RIGHT) selected = 1;
        else if (key == '\t' || key == KEY_UP || key == KEY_DOWN) selected = 1 - selected;
        else if (key == '\n') { vga_clear(); return (selected == 0); }
        else if (key == 27) { vga_clear(); return 0; }
    }
}

/* ============================================================================
 * Main Editor Entry Point
 * ============================================================================ */

void em_run(const char *filename) {
    if (!em_confirm_system_file(filename)) {
        return;
    }

    cur_filename = filename;
    buf_len = 0;
    cursor_pos = 0;
    scroll_line = 0;
    scroll_col = 0;
    mode = MODE_EDIT;
    is_dirty = 0;
    cmd_len = 0;
    msg_buf[0] = '\0';
    msg_is_err = 0;

    fs_log_change("VIEW", "root", filename);

    struct fs_file *f = fs_find(filename);
    if (f) {
        buf_len = f->size;
        if (buf_len >= EM_BUF_SIZE) buf_len = EM_BUF_SIZE - 1;
        memcpy(buffer, f->data, buf_len);
        buffer[buf_len] = '\0';
    } else {
        buffer[0] = '\0';
        buf_len = 0;
    }

    detect_file_type();
    refresh_diagnostics();

    /* Auto-jump directly to first error line if file has compile/syntax errors! */
    if (live_diag.error_count > 0) {
        goto_line_1based(live_diag.errors[0].line);
    } else {
        const struct compasm_diag_report *last = compasm_get_last_diag();
        if (last && last->error_count > 0 && strcmp(last->filename, filename) == 0) {
            goto_line_1based(last->errors[0].line);
        }
    }

    em_render();

    while (1) {
        int c = kbd_getchar();

        if (mode == MODE_COMMAND) {
            if (c == 27 || c == KEY_ALT) {
                mode = MODE_EDIT;
                cmd_len = 0;
                msg_buf[0] = '\0';
            } else if (c == '\n') {
                if (execute_em_command()) {
                    break;
                }
            } else if (c == '\b') {
                if (cmd_len > 0) cmd_len--;
                else mode = MODE_EDIT;
            } else if (c >= 32 && c <= 126) {
                if (cmd_len < sizeof(cmd_buf) - 1) {
                    cmd_buf[cmd_len++] = (char)c;
                }
            }
        } else {
            msg_buf[0] = '\0';
            msg_is_err = 0;
            if (c == KEY_ALT) {
                mode = MODE_COMMAND;
                cmd_len = 0;
            } else if (c == KEY_UP) {
                em_move_up();
            } else if (c == KEY_DOWN) {
                em_move_down();
            } else if (c == KEY_LEFT) {
                em_move_left();
            } else if (c == KEY_RIGHT) {
                em_move_right();
            } else if (c == KEY_HOME) {
                em_move_home();
            } else if (c == KEY_END) {
                em_move_end();
            } else if (c == KEY_PGUP) {
                em_move_lines(-15);
            } else if (c == KEY_PGDN) {
                em_move_lines(15);
            } else if (c == KEY_SCROLL_UP) {
                em_move_lines(-3);
            } else if (c == KEY_SCROLL_DOWN) {
                em_move_lines(3);
            } else if (c == KEY_DELETE) {
                em_delete_char();
            } else if (c == '\b') {
                em_backspace();
            } else if (c == '\n') {
                em_insert_newline_autoindent();
            } else if (c == '\t') {
                for (int t = 0; t < 4; t++) em_insert_raw(' ');
                refresh_diagnostics();
            } else if ((c >= 32 && c <= 255) && c != 127) {
                em_insert_char((char)c);
            }
        }

        em_render();
    }
}
