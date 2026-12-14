#include "wrk.h"
#include "vga.h"
#include "string.h"
#include "types.h"

static int g_wrk_active = 0;
static int g_wrk_paused = 0;
static uint32_t g_wrk_step_no = 0;
static uint64_t g_wrk_start_tsc = 0;
static uint64_t g_wrk_last_tsc = 0;

static uint64_t wrk_rdtsc(void) {
    uint32_t lo = 0, hi = 0;
    __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi));
    return ((uint64_t)hi << 32) | lo;
}

static void wrk_print_u64(uint64_t val) {
    char buf[24];
    int i = 0;
    if (val == 0) {
        vga_putchar('0');
        return;
    }
    while (val > 0 && i < 22) {
        buf[i++] = (char)('0' + (val % 10ULL));
        val /= 10ULL;
    }
    while (i > 0) {
        vga_putchar(buf[--i]);
    }
}

static void wrk_print_i64(int64_t val) {
    if (val < 0) {
        vga_putchar('-');
        wrk_print_u64((uint64_t)(-(val + 1)) + 1ULL);
    } else {
        wrk_print_u64((uint64_t)val);
    }
}

static void wrk_print_hex(uint64_t val) {
    char hx[17];
    utoa_hex(val, hx);
    vga_puts("0x");
    vga_puts(hx);
}

static void wrk_prefix(const char *stage) {
    uint64_t now = wrk_rdtsc();
    uint64_t delta = now - g_wrk_last_tsc;
    g_wrk_last_tsc = now;
    g_wrk_step_no++;

    uint8_t saved_fg = vga_get_current_color();

    vga_set_color(VGA_COLOR_DARK_GREY, VGA_COLOR_BLACK);
    vga_putchar('[');
    if (g_wrk_step_no < 10) vga_putchar('0');
    wrk_print_u64(g_wrk_step_no);
    vga_puts("] ");

    vga_set_color(VGA_COLOR_LIGHT_MAGENTA, VGA_COLOR_BLACK);
    vga_puts("[WRK:");
    vga_set_color(VGA_COLOR_LIGHT_CYAN, VGA_COLOR_BLACK);
    vga_puts(stage ? stage : "SYS");
    vga_set_color(VGA_COLOR_LIGHT_MAGENTA, VGA_COLOR_BLACK);
    vga_puts("] ");

    vga_set_color(VGA_COLOR_DARK_GREY, VGA_COLOR_BLACK);
    vga_puts("(+");
    wrk_print_u64(delta);
    vga_puts("c) ");

    vga_set_color(saved_fg, VGA_COLOR_BLACK);
}

int wrk_is_enabled(void) {
    return (g_wrk_active && !g_wrk_paused);
}

void wrk_set_paused(int paused) {
    g_wrk_paused = paused ? 1 : 0;
}

void wrk_begin(const char *cmd_line) {
    g_wrk_active = 1;
    g_wrk_paused = 0;
    g_wrk_step_no = 0;
    g_wrk_start_tsc = wrk_rdtsc();
    g_wrk_last_tsc = g_wrk_start_tsc;

    vga_set_color(VGA_COLOR_LIGHT_MAGENTA, VGA_COLOR_BLACK);
    vga_puts("==[WRK TRACE START] ");
    vga_set_color(VGA_COLOR_YELLOW, VGA_COLOR_BLACK);
    vga_puts(cmd_line ? cmd_line : "");
    vga_set_color(VGA_COLOR_LIGHT_MAGENTA, VGA_COLOR_BLACK);
    vga_puts(" ==\n");
    vga_set_color(VGA_COLOR_WHITE, VGA_COLOR_BLACK);
}

void wrk_end(const char *cmd_name, int exit_code) {
    if (!g_wrk_active) return;

    uint64_t total = wrk_rdtsc() - g_wrk_start_tsc;
    vga_set_color(VGA_COLOR_LIGHT_MAGENTA, VGA_COLOR_BLACK);
    vga_puts("==[WRK TRACE DONE] ");
    vga_set_color(VGA_COLOR_WHITE, VGA_COLOR_BLACK);
    vga_puts(cmd_name ? cmd_name : "cmd");
    vga_puts(" | status=");
    if (exit_code == 0) {
        vga_set_color(VGA_COLOR_LIGHT_GREEN, VGA_COLOR_BLACK);
        vga_puts("0 (OK)");
    } else {
        vga_set_color(VGA_COLOR_LIGHT_RED, VGA_COLOR_BLACK);
        wrk_print_i64(exit_code);
        vga_puts(" (ERR)");
    }
    vga_set_color(VGA_COLOR_LIGHT_GREY, VGA_COLOR_BLACK);
    vga_puts(" | steps=");
    wrk_print_u64(g_wrk_step_no);
    vga_puts(" | total=");
    wrk_print_u64(total);
    vga_puts(" cycles ==\n");
    vga_set_color(VGA_COLOR_WHITE, VGA_COLOR_BLACK);

    g_wrk_active = 0;
}

void wrk_step(const char *stage, const char *msg) {
    if (!wrk_is_enabled()) return;
    wrk_prefix(stage);
    vga_set_color(VGA_COLOR_LIGHT_GREY, VGA_COLOR_BLACK);
    vga_puts(msg ? msg : "");
    vga_putchar('\n');
    vga_set_color(VGA_COLOR_WHITE, VGA_COLOR_BLACK);
}

void wrk_kv(const char *stage, const char *key, const char *val) {
    if (!wrk_is_enabled()) return;
    wrk_prefix(stage);
    vga_set_color(VGA_COLOR_LIGHT_GREY, VGA_COLOR_BLACK);
    vga_puts(key ? key : "");
    vga_puts(": ");
    vga_set_color(VGA_COLOR_WHITE, VGA_COLOR_BLACK);
    vga_puts(val ? val : "");
    vga_putchar('\n');
}

void wrk_num(const char *stage, const char *msg, int64_t val, const char *unit) {
    if (!wrk_is_enabled()) return;
    wrk_prefix(stage);
    vga_set_color(VGA_COLOR_LIGHT_GREY, VGA_COLOR_BLACK);
    vga_puts(msg ? msg : "");
    vga_puts(": ");
    vga_set_color(VGA_COLOR_YELLOW, VGA_COLOR_BLACK);
    wrk_print_i64(val);
    if (unit && unit[0]) {
        vga_set_color(VGA_COLOR_LIGHT_GREY, VGA_COLOR_BLACK);
        vga_putchar(' ');
        vga_puts(unit);
    }
    vga_putchar('\n');
    vga_set_color(VGA_COLOR_WHITE, VGA_COLOR_BLACK);
}

void wrk_hex(const char *stage, const char *msg, uint64_t val) {
    if (!wrk_is_enabled()) return;
    wrk_prefix(stage);
    vga_set_color(VGA_COLOR_LIGHT_GREY, VGA_COLOR_BLACK);
    vga_puts(msg ? msg : "");
    vga_puts(": ");
    vga_set_color(VGA_COLOR_CYAN, VGA_COLOR_BLACK);
    wrk_print_hex(val);
    vga_putchar('\n');
    vga_set_color(VGA_COLOR_WHITE, VGA_COLOR_BLACK);
}

void wrk_opt(int line, const char *rule, const char *detail) {
    if (!wrk_is_enabled()) return;
    wrk_prefix("OPT");
    vga_set_color(VGA_COLOR_YELLOW, VGA_COLOR_BLACK);
    vga_puts("L");
    wrk_print_i64(line);
    vga_set_color(VGA_COLOR_LIGHT_GREEN, VGA_COLOR_BLACK);
    vga_puts(" ");
    vga_puts(rule ? rule : "");
    if (detail && detail[0]) {
        vga_set_color(VGA_COLOR_LIGHT_GREY, VGA_COLOR_BLACK);
        vga_puts(" -> ");
        vga_puts(detail);
    }
    vga_putchar('\n');
    vga_set_color(VGA_COLOR_WHITE, VGA_COLOR_BLACK);
}

void wrk_reloc(const char *sym_name, uint32_t patch_off, int64_t disp, const char *kind) {
    if (!wrk_is_enabled()) return;
    wrk_prefix("LINK");
    vga_set_color(VGA_COLOR_LIGHT_GREY, VGA_COLOR_BLACK);
    vga_puts("patch ");
    vga_set_color(VGA_COLOR_CYAN, VGA_COLOR_BLACK);
    wrk_print_hex(patch_off);
    vga_set_color(VGA_COLOR_LIGHT_GREY, VGA_COLOR_BLACK);
    vga_puts(" (");
    vga_puts(kind ? kind : "REL");
    vga_puts(") -> ");
    vga_set_color(VGA_COLOR_LIGHT_GREEN, VGA_COLOR_BLACK);
    vga_puts(sym_name ? sym_name : "?");
    vga_set_color(VGA_COLOR_LIGHT_GREY, VGA_COLOR_BLACK);
    vga_puts(" disp=");
    vga_set_color(VGA_COLOR_YELLOW, VGA_COLOR_BLACK);
    wrk_print_i64(disp);
    vga_putchar('\n');
    vga_set_color(VGA_COLOR_WHITE, VGA_COLOR_BLACK);
}
