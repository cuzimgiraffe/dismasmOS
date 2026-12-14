#ifndef IDT_H
#define IDT_H

#include "types.h"

/* 64-bit IDT gate descriptor */
struct idt_entry {
    uint16_t base_low;
    uint16_t selector;
    uint8_t ist;
    uint8_t flags;
    uint16_t base_mid;
    uint32_t base_high;
    uint32_t zero;
} __attribute__((packed));

/* IDTR pointer descriptor */
struct idt_ptr {
    uint16_t limit;
    uint64_t base;
} __attribute__((packed));

/* Saved registers for int 0x80 */
struct syscall_regs {
    uint64_t r15, r14, r13, r12, r11, r10, r9, r8;
    uint64_t rdi, rsi, rbp, rbx, rdx, rcx, rax;
};

void idt_set_gate(uint8_t num, uint64_t base, uint16_t sel, uint8_t flags);
void idt_init(void);
void exc_handler(uint64_t has_err, uint64_t err_code, uint64_t rip);
void syscall_handler(struct syscall_regs *regs);
uint64_t compasm_exec_trampoline(void *entry_ptr);
void compasm_longjmp_exit(uint64_t exit_code);
extern volatile uint64_t compasm_in_exec;

#endif
