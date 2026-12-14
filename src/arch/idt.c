#include "idt.h"
#include "string.h"
#include "vga.h"
#include "kbd.h"
#include "io.h"

extern void idt_load(struct idt_ptr *ptr);
extern void isr_kbd_entry(void);
extern void isr_mouse_entry(void);
extern void isr_syscall_entry(void);
extern void isr_default(void);

static struct idt_entry idt[256];
static struct idt_ptr idt_p;

void idt_set_gate(uint8_t num, uint64_t base, uint16_t sel, uint8_t flags) {
    idt[num].base_low = (uint16_t)(base & 0xFFFF);
    idt[num].selector = sel;
    idt[num].ist = 0;
    idt[num].flags = flags;
    idt[num].base_mid = (uint16_t)((base >> 16) & 0xFFFF);
    idt[num].base_high = (uint32_t)((base >> 32) & 0xFFFFFFFF);
    idt[num].zero = 0;
}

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

/*
 * dismasmOS int 0x80 Syscall ABI for compiled x86_64 user ASM programs:
 *   rax = 1 : SYS_WRITE     (rsi = ptr, rdx = len or 0 for NUL-terminated) -> rax = bytes written
 *   rax = 2 : SYS_PRINT_INT (rdi = signed 64-bit integer)
 *   rax = 3 : SYS_PRINT_HEX (rdi = unsigned 64-bit integer)
 *   rax = 4 : SYS_PUTCHAR   (rdi = ASCII char)
 *   rax = 5 : SYS_SETCOLOR  (rdi = fg 0..15, rsi = bg 0..15)
 *   rax = 6 : SYS_CLEAR     (clear VGA screen)
 *   rax = 7 : SYS_GETCHAR   () -> rax = keycode / ASCII
 *   rax = 8 : SYS_RDTSC     () -> rax = 64-bit CPU TSC
 *   rax = 9 : SYS_SLEEP     (rdi = io_wait iterations, capped at 5000000)
 *   rax = 60: SYS_EXIT      (rdi = exit code)
 */
void syscall_handler(struct syscall_regs *regs) {
    if (!regs) {
        return;
    }

    switch (regs->rax) {
        case 1: { /* SYS_WRITE */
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
        case 2: { /* SYS_PRINT_INT */
            print_i64((int64_t)regs->rdi);
            regs->rax = 0;
            break;
        }
        case 3: { /* SYS_PRINT_HEX */
            char hex[17];
            utoa_hex(regs->rdi, hex);
            vga_puts("0x");
            vga_puts(hex);
            regs->rax = 0;
            break;
        }
        case 4: { /* SYS_PUTCHAR */
            vga_putchar((char)(regs->rdi & 0xFF));
            regs->rax = 0;
            break;
        }
        case 5: { /* SYS_SETCOLOR */
            uint8_t fg = (uint8_t)(regs->rdi & 0x0F);
            uint8_t bg = (uint8_t)(regs->rsi & 0x0F);
            vga_set_color(fg, bg);
            regs->rax = 0;
            break;
        }
        case 6: { /* SYS_CLEAR */
            vga_clear();
            regs->rax = 0;
            break;
        }
        case 7: { /* SYS_GETCHAR */
            regs->rax = (uint64_t)kbd_getchar();
            break;
        }
        case 8: { /* SYS_RDTSC */
            uint32_t lo = 0, hi = 0;
            __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi));
            regs->rax = ((uint64_t)hi << 32) | lo;
            break;
        }
        case 9: { /* SYS_SLEEP */
            uint64_t cnt = regs->rdi;
            if (cnt > 5000000ULL) cnt = 5000000ULL;
            for (volatile uint64_t i = 0; i < cnt; i++) {
                io_wait();
            }
            regs->rax = 0;
            break;
        }
        case 60: { /* SYS_EXIT */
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

void idt_init(void) {
    idt_p.limit = (uint16_t)(sizeof(struct idt_entry) * 256 - 1);
    idt_p.base = (uint64_t)(uintptr_t)&idt;

    memset(&idt, 0, sizeof(struct idt_entry) * 256);

    for (int i = 0; i < 256; i++) {
        idt_set_gate((uint8_t)i, (uint64_t)(uintptr_t)isr_default, 0x08, 0x8E);
    }

    idt_set_gate(33, (uint64_t)(uintptr_t)isr_kbd_entry, 0x08, 0x8E);
    idt_set_gate(44, (uint64_t)(uintptr_t)isr_mouse_entry, 0x08, 0x8E);
    /* Vector 0x80 (128): 64-bit Trap Gate (0x8F) for user ASM syscalls */
    idt_set_gate(0x80, (uint64_t)(uintptr_t)isr_syscall_entry, 0x08, 0x8F);

    idt_load(&idt_p);
}
