#include "idt.h"
#include "string.h"
#include "vga.h"
#include "kbd.h"
#include "io.h"

extern void idt_load(struct idt_ptr *ptr);
extern void isr_kbd_entry(void);
extern void isr_mouse_entry(void);
extern void isr_syscall_entry(void);
extern void isr_exc_noerr(void);
extern void isr_exc_err(void);
extern void isr_default(void);

static struct idt_entry idt[256];
static struct idt_ptr idt_p;

/* Register 64-bit IDT interrupt gate */
void idt_set_gate(uint8_t num, uint64_t base, uint16_t sel, uint8_t flags) {
    idt[num].base_low = (uint16_t)(base & 0xFFFF);
    idt[num].selector = sel;
    idt[num].ist = 0;
    idt[num].flags = flags;
    idt[num].base_mid = (uint16_t)((base >> 16) & 0xFFFF);
    idt[num].base_high = (uint32_t)((base >> 32) & 0xFFFFFFFF);
    idt[num].zero = 0;
}

/* Print signed 64-bit decimal integer */
static void print_i64(int64_t val) {
    char buf[32];
    int idx = 0;
    uint64_t u;
    if (val < 0) {
        vga_putchar('-');
        u = (uint64_t)(-(val + 1)) + 1ULL;
    } else {
        u = (uint64_t)val;
    }
    if (u == 0) {
        vga_putchar('0');
        return;
    }
    while (u > 0 && idx < 30) {
        buf[idx++] = (char)('0' + (u % 10ULL));
        u /= 10ULL;
    }
    while (idx > 0) {
        vga_putchar(buf[--idx]);
    }
}

/* Handle CPU exceptions safely */
void exc_handler(uint64_t has_err, uint64_t err_code, uint64_t rip) {
    char hex[17];
    vga_set_color(VGA_COLOR_LIGHT_RED, VGA_COLOR_BLACK);
    vga_puts("\n[FAULT] CPU exception at RIP=0x");
    utoa_hex(rip, hex);
    vga_puts(hex);
    if (has_err) {
        vga_puts(" err=0x");
        utoa_hex(err_code, hex);
        vga_puts(hex);
    }
    vga_putchar('\n');
    vga_set_color(VGA_COLOR_WHITE, VGA_COLOR_BLACK);

    /* Unwind user ASM execution cleanly */
    if (compasm_in_exec) {
        compasm_longjmp_exit((uint64_t)-1);
    }

    /* Halt on fatal kernel fault */
    __asm__ volatile("cli; 1: hlt; jmp 1b");
}

/* Dispatch int 0x80 user syscalls */
void syscall_handler(struct syscall_regs *regs) {
    if (!regs) {
        return;
    }

    switch (regs->rax) {
        case 1: { /* Print string to VGA */
            const char *s = (const char *)(uintptr_t)regs->rsi;
            uint64_t len = regs->rdx;
            if (!s) {
                regs->rax = 0;
                return;
            }
            if (len == 0) {
                size_t n = 0;
                while (s[n] != '\0' && n < 4096) {
                    vga_putchar(s[n]);
                    n++;
                }
                regs->rax = (uint64_t)n;
            } else {
                if (len > 4096) len = 4096;
                vga_write(s, (size_t)len);
                regs->rax = len;
            }
            break;
        }
        case 2: { /* Print signed 64-bit integer */
            print_i64((int64_t)regs->rdi);
            regs->rax = 0;
            break;
        }
        case 3: { /* Print 64-bit hex value */
            char hex[17];
            utoa_hex(regs->rdi, hex);
            vga_puts("0x");
            vga_puts(hex);
            regs->rax = 0;
            break;
        }
        case 4: { /* Print single ASCII character */
            vga_putchar((char)(regs->rdi & 0xFF));
            regs->rax = 0;
            break;
        }
        case 5: { /* Set VGA foreground/background color */
            uint8_t fg = (uint8_t)(regs->rdi & 0x0F);
            uint8_t bg = (uint8_t)(regs->rsi & 0x0F);
            vga_set_color(fg, bg);
            regs->rax = 0;
            break;
        }
        case 6: { /* Clear console screen */
            vga_clear();
            regs->rax = 0;
            break;
        }
        case 7: { /* Read next keyboard key */
            regs->rax = (uint64_t)kbd_getchar();
            break;
        }
        case 8: { /* Read CPU timestamp counter */
            uint32_t lo = 0, hi = 0;
            __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi));
            regs->rax = ((uint64_t)hi << 32) | lo;
            break;
        }
        case 9: { /* Short I/O wait delay */
            uint64_t cnt = regs->rdi;
            if (cnt > 5000000ULL) cnt = 5000000ULL;
            for (volatile uint64_t i = 0; i < cnt; i++) {
                io_wait();
            }
            regs->rax = 0;
            break;
        }
        case 60: { /* Exit program cleanly */
            if (compasm_in_exec) {
                compasm_longjmp_exit(regs->rdi);
            }
            regs->rax = regs->rdi;
            break;
        }
        default:
            regs->rax = (uint64_t)-1;
            break;
    }
}

/* Initialize 256-entry 64-bit IDT */
void idt_init(void) {
    idt_p.limit = (uint16_t)(sizeof(struct idt_entry) * 256 - 1);
    idt_p.base = (uint64_t)(uintptr_t)&idt;

    memset(&idt, 0, sizeof(struct idt_entry) * 256);

    /* Bind CPU exception vectors 0..31 */
    for (int i = 0; i < 32; i++) {
        int has_err = (i == 8 || i == 10 || i == 11 || i == 12 ||
                       i == 13 || i == 14 || i == 17 || i == 21);
        uint64_t handler = has_err ? (uint64_t)(uintptr_t)isr_exc_err
                                   : (uint64_t)(uintptr_t)isr_exc_noerr;
        idt_set_gate((uint8_t)i, handler, 0x08, 0x8E);
    }

    /* Bind default IRQ handler 32..255 */
    for (int i = 32; i < 256; i++) {
        idt_set_gate((uint8_t)i, (uint64_t)(uintptr_t)isr_default, 0x08, 0x8E);
    }

    /* Register keyboard, mouse, syscall gates */
    idt_set_gate(33, (uint64_t)(uintptr_t)isr_kbd_entry, 0x08, 0x8E);
    idt_set_gate(44, (uint64_t)(uintptr_t)isr_mouse_entry, 0x08, 0x8E);
    idt_set_gate(0x80, (uint64_t)(uintptr_t)isr_syscall_entry, 0x08, 0x8F);

    idt_load(&idt_p);
}
