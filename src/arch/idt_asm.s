.code64
.section .text
.global idt_load
.global isr_kbd_entry
.global isr_mouse_entry
.global isr_syscall_entry
.global isr_exc_noerr
.global isr_exc_err
.global isr_default
.extern kbd_handler
.extern mouse_handler
.extern syscall_handler
.extern exc_handler

/* Load 64-bit IDT descriptor */
idt_load:
    lidt (%rdi)
    ret

/* Acknowledge unhandled PIC IRQs */
isr_default:
    push %rax
    movb $0x20, %al
    outb %al, $0xA0
    outb %al, $0x20
    pop %rax
    iretq

/* CPU exception without error code */
isr_exc_noerr:
    pushq $0
    mov $0, %rdi
    mov (%rsp), %rsi
    mov 8(%rsp), %rdx
    and $-16, %rsp
    cld
    call exc_handler
    cli
1:  hlt
    jmp 1b

/* CPU exception with error code */
isr_exc_err:
    mov $1, %rdi
    mov (%rsp), %rsi
    mov 8(%rsp), %rdx
    and $-16, %rsp
    cld
    call exc_handler
    cli
2:  hlt
    jmp 2b

/* PS/2 keyboard IRQ1 stub */
isr_kbd_entry:
    push %rax
    push %rcx
    push %rdx
    push %rbx
    push %rbp
    push %rsi
    push %rdi
    push %r8
    push %r9
    push %r10
    push %r11
    push %r12
    push %r13
    push %r14
    push %r15
    cld
    call kbd_handler
    pop %r15
    pop %r14
    pop %r13
    pop %r12
    pop %r11
    pop %r10
    pop %r9
    pop %r8
    pop %rdi
    pop %rsi
    pop %rbp
    pop %rbx
    pop %rdx
    pop %rcx
    pop %rax
    iretq

/* PS/2 mouse IRQ12 stub */
isr_mouse_entry:
    push %rax
    push %rcx
    push %rdx
    push %rbx
    push %rbp
    push %rsi
    push %rdi
    push %r8
    push %r9
    push %r10
    push %r11
    push %r12
    push %r13
    push %r14
    push %r15
    cld
    call mouse_handler
    pop %r15
    pop %r14
    pop %r13
    pop %r12
    pop %r11
    pop %r10
    pop %r9
    pop %r8
    pop %rdi
    pop %rsi
    pop %rbp
    pop %rbx
    pop %rdx
    pop %rcx
    pop %rax
    iretq

/* Software int 0x80 syscall stub */
isr_syscall_entry:
    push %rax
    push %rcx
    push %rdx
    push %rbx
    push %rbp
    push %rsi
    push %rdi
    push %r8
    push %r9
    push %r10
    push %r11
    push %r12
    push %r13
    push %r14
    push %r15
    mov %rsp, %rdi
    mov %rsp, %rbx
    and $-16, %rsp
    cld
    call syscall_handler
    mov %rbx, %rsp
    pop %r15
    pop %r14
    pop %r13
    pop %r12
    pop %r11
    pop %r10
    pop %r9
    pop %r8
    pop %rdi
    pop %rsi
    pop %rbp
    pop %rbx
    pop %rdx
    pop %rcx
    pop %rax
    iretq

.section .bss
.align 8
.global compasm_saved_rsp
.global compasm_in_exec
compasm_saved_rsp:
    .quad 0
compasm_in_exec:
    .quad 0

.section .text
.global compasm_exec_trampoline
.global compasm_longjmp_exit

/* Execute user code safely */
compasm_exec_trampoline:
    push %rbx
    push %rbp
    push %r12
    push %r13
    push %r14
    push %r15
    mov %rsp, compasm_saved_rsp(%rip)
    movq $1, compasm_in_exec(%rip)
    mov %rdi, %r11
    xor %rax, %rax
    xor %rcx, %rcx
    xor %rdx, %rdx
    xor %rsi, %rsi
    xor %rdi, %rdi
    xor %r8, %r8
    xor %r9, %r9
    xor %r10, %r10
    sub $8, %rsp
    call *%r11
.Lcompasm_done:
    cld
    movq $0, compasm_in_exec(%rip)
    mov compasm_saved_rsp(%rip), %rsp
    pop %r15
    pop %r14
    pop %r13
    pop %r12
    pop %rbp
    pop %rbx
    ret

/* Unwind stack back to shell */
compasm_longjmp_exit:
    mov %rdi, %rax
    sti
    jmp .Lcompasm_done
