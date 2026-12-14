; Live bare-metal hardware monitor

%ifidn __OUTPUT_FORMAT__, elf32
    [BITS 32]
    %define REG_DI edi
    %define REG_SI esi
    %define REG_AX eax
    %define REG_BX ebx
    %define REG_CX ecx
    %define REG_DX edx
    %define REG_SP esp
    %define REG_BP ebp
%else
    [BITS 64]
    default rel
    %define REG_DI rdi
    %define REG_SI rsi
    %define REG_AX rax
    %define REG_BX rbx
    %define REG_CX rcx
    %define REG_DX rdx
    %define REG_SP rsp
    %define REG_BP rbp
%endif

VGA_BASE            equ 0xB8000
VGA_COLS            equ 80
VGA_ROWS            equ 25

; VGA color attribute constants
ATTR_HEADER         equ 0x1F
ATTR_DIVIDER        equ 0x03
ATTR_LABEL          equ 0x0B
ATTR_TEXT           equ 0x07
ATTR_VAL_WHITE      equ 0x0F
ATTR_VAL_YELLOW     equ 0x0E
ATTR_VAL_GREEN      equ 0x0A
ATTR_VAL_RED        equ 0x0C
ATTR_FOOTER         equ 0x2F

; Legacy hardware I/O ports
PORT_KBD_DATA       equ 0x60
PORT_KBD_STATUS     equ 0x64
PORT_RTC_INDEX      equ 0x70
PORT_RTC_DATA       equ 0x71
PORT_ATA_STATUS     equ 0x1F7
PORT_PIT_CH0        equ 0x40
PORT_PIT_CMD        equ 0x43

section .bss
align 16
global prev_tsc_low

; Static monitor telemetry variables
prev_tsc_low:       resd 1
snap_eax:           resd 1
snap_ebx:           resd 1
snap_esp:           resd 1
snap_cr0:           resd 1
snap_cr3:           resd 1
snap_eflags:        resd 1
snap_pit:           resw 1
last_scancode_pr:   resb 1
status_64_pr:       resb 1

extern last_io_lba
extern last_ata_status

section .data
align 4
str_banner:
    db " [dismasmOS] BARE-METAL LIVE HARDWARE MONITOR ('pr') | [ESC] / [q] Quit ", 0
str_sec_rtc:
    db " [CMOS RTC]      Current Time: ", 0
str_rtc_note:
    db " (Ports 0x70/0x71, live RTC)", 0
str_sec_cpu:
    db " [CPU TIMING]    TSC Counter:  0x", 0
str_sec_delta:
    db "  Delta/Frame: 0x", 0
str_sec_reg1:
    db " [CPU REGISTERS] EAX: 0x", 0
str_sec_reg2:
    db "  EBX: 0x", 0
str_sec_reg3:
    db "  ESP: 0x", 0
str_sec_ctrl1:
    db " [CTRL & FLAGS]  CR0: 0x", 0
str_sec_ctrl2:
    db "  CR3: 0x", 0
str_sec_ctrl3:
    db "  FLG: 0x", 0
str_sec_ata1:
    db " [ATA DISK I/O]  Status (0x1F7): 0x", 0
str_sec_ata_bsy:
    db " [BSY:", 0
str_sec_ata_rdy:
    db " DRDY:", 0
str_sec_ata_err:
    db " ERR:", 0
str_bracket_close:
    db "]", 0
str_sec_lba:
    db " [ATA LAST LBA]  Last I/O Sector (LBA):  0x", 0
str_sec_kbd1:
    db " [KEYBOARD I/O]  Port 0x60 Scancode: 0x", 0
str_sec_kbd2:
    db "  Status Port 0x64: 0x", 0
str_info_title:
    db " [ARCHITECTURE & PERFORMANCE FEATURES]", 0
str_info_1:
    db " * Direct VGA VRAM writes to 0x000B8000 (completely flicker-free)", 0
str_info_2:
    db " * Cycle-optimized string instructions: stosw, lodsb, rep stosw", 0
str_info_3:
    db " * Live CMOS RTC clock with UIP sync and BCD/binary decode", 0
str_info_4:
    db " * High-precision cycle timing via CPU RDTSC and PIT Counter Ch0", 0
str_info_5:
    db " * Raw hardware polling on ports 0x1F7 (ATA) and 0x60/0x64 (PS/2)", 0
str_footer:
    db " LIVE REFRESH ACTIVE | Cycle-Optimized Loop | Press 'q' or ESC to exit ", 0

section .text
global pr_monitor_loop

extern vga_clear
extern vga_update_cursor

; Run live hardware monitor loop
pr_monitor_loop:
%ifidn __OUTPUT_FORMAT__, elf32
    push ebx
    push ebp
    push esi
    push edi
%else
    push rbx
    push rbp
    push r12
    push r13
    push r14
    push r15
    sub rsp, 8                  ; Align stack to 16 bytes
%endif

    ; Capture initial register snapshot
    mov [snap_eax], eax
    mov [snap_ebx], ebx
    mov [snap_esp], esp

    ; Reset hardware cursor to origin
%ifidn __OUTPUT_FORMAT__, elf32
    push 0
    push 0
    call vga_update_cursor
    add esp, 8
%else
    xor edi, edi
    xor esi, esi
    call vga_update_cursor
%endif

    ; Draw static monitor frame
    call render_static_layout

    ; Capture initial TSC baseline
    rdtsc
    mov [prev_tsc_low], eax

    ; Drain pending PS/2 bytes
    mov ecx, 64
.drain_kbd_init:
    in al, PORT_KBD_STATUS
    test al, 0x01
    jz .kbd_ready
    in al, PORT_KBD_DATA
    dec ecx
    jnz .drain_kbd_init
.kbd_ready:

    ; Mask interrupts during raw polling
    cli

.live_loop:
    ; Poll PS/2 controller status
    in al, PORT_KBD_STATUS
    mov [status_64_pr], al
    test al, 0x01
    jz .no_key_pressed

    ; Ignore auxiliary mouse bytes
    mov bl, al
    in al, PORT_KBD_DATA
    test bl, 0x20
    jnz .no_key_pressed

    mov [last_scancode_pr], al

    ; Exit on ESC or 'q'
    cmp al, 0x01
    je .exit_monitor
    cmp al, 0x10
    je .exit_monitor

.no_key_pressed:
    ; Wait for RTC UIP clear
    mov ecx, 100000
.wait_uip:
    mov al, 0x0A
    out PORT_RTC_INDEX, al
    in al, PORT_RTC_DATA
    test al, 0x80
    jz .uip_ready
    dec ecx
    jnz .wait_uip
.uip_ready:

    ; Read CMOS status B mode
    mov al, 0x0B
    out PORT_RTC_INDEX, al
    in al, PORT_RTC_DATA
    mov bh, al

    ; Read hours, minutes, seconds
    mov al, 0x04
    out PORT_RTC_INDEX, al
    in al, PORT_RTC_DATA
    mov cl, al

    mov al, 0x02
    out PORT_RTC_INDEX, al
    in al, PORT_RTC_DATA
    mov ch, al

    mov al, 0x00
    out PORT_RTC_INDEX, al
    in al, PORT_RTC_DATA
    mov dl, al

    ; Convert binary RTC to BCD
    test bh, 0x04
    jz .rtc_is_bcd
    mov al, cl
    call bin_to_bcd
    mov cl, al
    mov al, ch
    call bin_to_bcd
    mov ch, al
    mov al, dl
    call bin_to_bcd
    mov dl, al
.rtc_is_bcd:

    ; Render HH:MM:SS at row 2
    mov REG_DI, VGA_BASE + (2 * 80 + 33) * 2
    mov ah, ATTR_VAL_YELLOW

    mov al, cl
    shr al, 4
    add al, '0'
    stosw
    mov al, cl
    and al, 0x0F
    add al, '0'
    stosw

    mov al, ':'
    stosw

    mov al, ch
    shr al, 4
    add al, '0'
    stosw
    mov al, ch
    and al, 0x0F
    add al, '0'
    stosw

    mov al, ':'
    stosw

    mov al, dl
    shr al, 4
    add al, '0'
    stosw
    mov al, dl
    and al, 0x0F
    add al, '0'
    stosw

    ; Latch PIT channel 0 counter
    mov al, 0x00
    out PORT_PIT_CMD, al
    in al, PORT_PIT_CH0
    mov bl, al
    in al, PORT_PIT_CH0
    mov bh, al
    mov [snap_pit], bx

    ; Sample 64-bit CPU TSC delta
    rdtsc
    mov ecx, eax
    mov ebx, eax
    sub ebx, [prev_tsc_low]
    mov [prev_tsc_low], ecx

    ; Render 64-bit TSC and delta
    mov REG_DI, VGA_BASE + (3 * 80 + 35) * 2
    push REG_CX
    mov ch, ATTR_VAL_WHITE
    mov eax, edx
    call write_hex32_vga
    pop REG_AX
    mov ch, ATTR_VAL_WHITE
    call write_hex32_vga

    mov REG_DI, VGA_BASE + (3 * 80 + 70) * 2
    mov ch, ATTR_VAL_GREEN
    mov eax, ebx
    call write_hex32_vga

    ; Read live CR0, CR3, FLAGS
%ifidn __OUTPUT_FORMAT__, elf32
    mov eax, cr0
    mov [snap_cr0], eax
    mov eax, cr3
    mov [snap_cr3], eax
    pushfd
    pop eax
    mov [snap_eflags], eax
%else
    mov rax, cr0
    mov [snap_cr0], eax
    mov rax, cr3
    mov [snap_cr3], eax
    pushfq
    pop rax
    mov [snap_eflags], eax
%endif

    ; Render CPU registers row 5
    mov REG_DI, VGA_BASE + (5 * 80 + 26) * 2
    mov ch, ATTR_VAL_WHITE
    mov eax, [snap_eax]
    call write_hex32_vga

    mov REG_DI, VGA_BASE + (5 * 80 + 45) * 2
    mov ch, ATTR_VAL_WHITE
    mov eax, [snap_ebx]
    call write_hex32_vga

    mov REG_DI, VGA_BASE + (5 * 80 + 64) * 2
    mov ch, ATTR_VAL_WHITE
    mov eax, [snap_esp]
    call write_hex32_vga

    ; Render control registers row 6
    mov REG_DI, VGA_BASE + (6 * 80 + 26) * 2
    mov ch, ATTR_VAL_YELLOW
    mov eax, [snap_cr0]
    call write_hex32_vga

    mov REG_DI, VGA_BASE + (6 * 80 + 45) * 2
    mov ch, ATTR_VAL_YELLOW
    mov eax, [snap_cr3]
    call write_hex32_vga

    mov REG_DI, VGA_BASE + (6 * 80 + 64) * 2
    mov ch, ATTR_VAL_YELLOW
    mov eax, [snap_eflags]
    call write_hex32_vga

    ; Poll ATA primary status register
    mov dx, PORT_ATA_STATUS
    in al, dx
    mov [last_ata_status], al
    mov cl, al

    mov REG_DI, VGA_BASE + (8 * 80 + 37) * 2
    mov ch, ATTR_VAL_WHITE
    mov al, cl
    call write_hex8_vga

    ; Render BSY flag at col 45
    mov REG_DI, VGA_BASE + (8 * 80 + 45) * 2
    test cl, 0x80
    jz .bsy_0
    mov ax, (ATTR_VAL_RED << 8) | '1'
    jmp .bsy_put
.bsy_0:
    mov ax, (ATTR_VAL_GREEN << 8) | '0'
.bsy_put:
    stosw

    ; Render DRDY flag at col 52
    mov REG_DI, VGA_BASE + (8 * 80 + 52) * 2
    test cl, 0x40
    jz .drdy_0
    mov ax, (ATTR_VAL_GREEN << 8) | '1'
    jmp .drdy_put
.drdy_0:
    mov ax, (ATTR_VAL_RED << 8) | '0'
.drdy_put:
    stosw

    ; Render ERR flag at col 58
    mov REG_DI, VGA_BASE + (8 * 80 + 58) * 2
    test cl, 0x01
    jz .err_0
    mov ax, (ATTR_VAL_RED << 8) | '1'
    jmp .err_put
.err_0:
    mov ax, (ATTR_VAL_GREEN << 8) | '0'
.err_put:
    stosw

    ; Render last ATA LBA sector
    mov REG_DI, VGA_BASE + (9 * 80 + 45) * 2
    mov ch, ATTR_VAL_WHITE
    mov eax, [last_io_lba]
    call write_hex32_vga

    ; Render keyboard scancode and status
    mov REG_DI, VGA_BASE + (11 * 80 + 41) * 2
    mov ch, ATTR_VAL_YELLOW
    mov al, [last_scancode_pr]
    call write_hex8_vga

    mov REG_DI, VGA_BASE + (11 * 80 + 67) * 2
    mov ch, ATTR_VAL_WHITE
    mov al, [status_64_pr]
    call write_hex8_vga

    ; Short pause between refreshes
    mov ecx, 150000
.delay_spin:
    pause
    dec ecx
    jnz .delay_spin

    jmp .live_loop

; Restore interrupts and clear screen
.exit_monitor:
    sti
    call vga_clear
%ifidn __OUTPUT_FORMAT__, elf32
    push 0
    push 0
    call vga_update_cursor
    add esp, 8
    pop edi
    pop esi
    pop ebp
    pop ebx
%else
    xor edi, edi
    xor esi, esi
    call vga_update_cursor
    add rsp, 8
    pop r15
    pop r14
    pop r13
    pop r12
    pop rbp
    pop rbx
%endif
    ret

; Convert binary byte 0..99 to BCD
bin_to_bcd:
    push REG_BX
    movzx eax, al
    mov bl, 10
    div bl
    shl al, 4
    or al, ah
    pop REG_BX
    ret

; Draw static monitor grid once
render_static_layout:
    mov REG_DI, VGA_BASE
    mov ax, (ATTR_TEXT << 8) | ' '
    mov ecx, VGA_COLS * VGA_ROWS
    cld
    rep stosw

    ; Top title banner
    mov REG_DI, VGA_BASE
    mov ax, (ATTR_HEADER << 8) | ' '
    mov ecx, VGA_COLS
    rep stosw
    mov REG_DI, VGA_BASE + 2
    mov ah, ATTR_HEADER
    lea REG_SI, [str_banner]
    call blit_str_vga

    ; Horizontal divider bars
    mov REG_DI, VGA_BASE + (1 * 80 * 2)
    call blit_divider_line
    mov REG_DI, VGA_BASE + (4 * 80 * 2)
    call blit_divider_line
    mov REG_DI, VGA_BASE + (7 * 80 * 2)
    call blit_divider_line
    mov REG_DI, VGA_BASE + (10 * 80 * 2)
    call blit_divider_line
    mov REG_DI, VGA_BASE + (12 * 80 * 2)
    call blit_divider_line

    ; RTC labels
    mov REG_DI, VGA_BASE + (2 * 80 + 2) * 2
    mov ah, ATTR_LABEL
    lea REG_SI, [str_sec_rtc]
    call blit_str_vga
    mov REG_DI, VGA_BASE + (2 * 80 + 44) * 2
    mov ah, ATTR_TEXT
    lea REG_SI, [str_rtc_note]
    call blit_str_vga

    ; CPU timing labels
    mov REG_DI, VGA_BASE + (3 * 80 + 2) * 2
    mov ah, ATTR_LABEL
    lea REG_SI, [str_sec_cpu]
    call blit_str_vga
    mov REG_DI, VGA_BASE + (3 * 80 + 53) * 2
    mov ah, ATTR_LABEL
    lea REG_SI, [str_sec_delta]
    call blit_str_vga

    ; Register row labels
    mov REG_DI, VGA_BASE + (5 * 80 + 2) * 2
    mov ah, ATTR_LABEL
    lea REG_SI, [str_sec_reg1]
    call blit_str_vga
    mov REG_DI, VGA_BASE + (5 * 80 + 36) * 2
    mov ah, ATTR_LABEL
    lea REG_SI, [str_sec_reg2]
    call blit_str_vga
    mov REG_DI, VGA_BASE + (5 * 80 + 55) * 2
    mov ah, ATTR_LABEL
    lea REG_SI, [str_sec_reg3]
    call blit_str_vga

    ; Control register labels
    mov REG_DI, VGA_BASE + (6 * 80 + 2) * 2
    mov ah, ATTR_LABEL
    lea REG_SI, [str_sec_ctrl1]
    call blit_str_vga
    mov REG_DI, VGA_BASE + (6 * 80 + 36) * 2
    mov ah, ATTR_LABEL
    lea REG_SI, [str_sec_ctrl2]
    call blit_str_vga
    mov REG_DI, VGA_BASE + (6 * 80 + 55) * 2
    mov ah, ATTR_LABEL
    lea REG_SI, [str_sec_ctrl3]
    call blit_str_vga

    ; ATA status labels
    mov REG_DI, VGA_BASE + (8 * 80 + 2) * 2
    mov ah, ATTR_LABEL
    lea REG_SI, [str_sec_ata1]
    call blit_str_vga
    mov REG_DI, VGA_BASE + (8 * 80 + 39) * 2
    mov ah, ATTR_TEXT
    lea REG_SI, [str_sec_ata_bsy]
    call blit_str_vga
    mov REG_DI, VGA_BASE + (8 * 80 + 46) * 2
    mov ah, ATTR_TEXT
    lea REG_SI, [str_sec_ata_rdy]
    call blit_str_vga
    mov REG_DI, VGA_BASE + (8 * 80 + 53) * 2
    mov ah, ATTR_TEXT
    lea REG_SI, [str_sec_ata_err]
    call blit_str_vga
    mov REG_DI, VGA_BASE + (8 * 80 + 59) * 2
    mov ah, ATTR_TEXT
    lea REG_SI, [str_bracket_close]
    call blit_str_vga

    ; ATA last LBA label
    mov REG_DI, VGA_BASE + (9 * 80 + 2) * 2
    mov ah, ATTR_LABEL
    lea REG_SI, [str_sec_lba]
    call blit_str_vga

    ; Keyboard status labels
    mov REG_DI, VGA_BASE + (11 * 80 + 2) * 2
    mov ah, ATTR_LABEL
    lea REG_SI, [str_sec_kbd1]
    call blit_str_vga
    mov REG_DI, VGA_BASE + (11 * 80 + 45) * 2
    mov ah, ATTR_LABEL
    lea REG_SI, [str_sec_kbd2]
    call blit_str_vga

    ; Architecture summary box
    mov REG_DI, VGA_BASE + (14 * 80 + 2) * 2
    mov ah, ATTR_LABEL
    lea REG_SI, [str_info_title]
    call blit_str_vga
    mov REG_DI, VGA_BASE + (15 * 80 + 2) * 2
    mov ah, ATTR_TEXT
    lea REG_SI, [str_info_1]
    call blit_str_vga
    mov REG_DI, VGA_BASE + (16 * 80 + 2) * 2
    mov ah, ATTR_TEXT
    lea REG_SI, [str_info_2]
    call blit_str_vga
    mov REG_DI, VGA_BASE + (17 * 80 + 2) * 2
    mov ah, ATTR_TEXT
    lea REG_SI, [str_info_3]
    call blit_str_vga
    mov REG_DI, VGA_BASE + (18 * 80 + 2) * 2
    mov ah, ATTR_TEXT
    lea REG_SI, [str_info_4]
    call blit_str_vga
    mov REG_DI, VGA_BASE + (19 * 80 + 2) * 2
    mov ah, ATTR_TEXT
    lea REG_SI, [str_info_5]
    call blit_str_vga

    ; Bottom status footer
    mov REG_DI, VGA_BASE + (24 * 80 * 2)
    mov ax, (ATTR_FOOTER << 8) | ' '
    mov ecx, VGA_COLS
    rep stosw
    mov REG_DI, VGA_BASE + (24 * 80 + 2) * 2
    mov ah, ATTR_FOOTER
    lea REG_SI, [str_footer]
    call blit_str_vga

    ret

; Draw 80-column horizontal divider
blit_divider_line:
    mov ax, (ATTR_DIVIDER << 8) | 0xC4
    mov ecx, VGA_COLS
    cld
    rep stosw
    ret

; Write string directly to VGA
blit_str_vga:
    cld
.loop:
    lodsb
    test al, al
    jz .done
    stosw
    jmp .loop
.done:
    ret

; Write 32-bit hex to VGA
write_hex32_vga:
    push REG_DX
    push REG_CX
    mov edx, eax
    mov ecx, 8
.h32_loop:
    rol edx, 4
    mov al, dl
    and al, 0x0F
    cmp al, 9
    jbe .d_digit
    add al, 'A' - 10 - '0'
.d_digit:
    add al, '0'
    mov ah, ch
    stosw
    dec ecx
    jnz .h32_loop
    pop REG_CX
    pop REG_DX
    ret

; Write 8-bit hex to VGA
write_hex8_vga:
    push REG_DX
    mov dl, al
    rol dl, 4
    mov al, dl
    and al, 0x0F
    cmp al, 9
    jbe .d1
    add al, 'A' - 10 - '0'
.d1:
    add al, '0'
    mov ah, ch
    stosw

    rol dl, 4
    mov al, dl
    and al, 0x0F
    cmp al, 9
    jbe .d2
    add al, 'A' - 10 - '0'
.d2:
    add al, '0'
    mov ah, ch
    stosw

    pop REG_DX
    ret
