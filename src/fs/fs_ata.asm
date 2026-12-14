; 64-bit ATA PIO LBA28 extent filesystem

default rel

; Primary ATA bus ports
ATA_PORT_DATA       equ 0x1F0
ATA_PORT_ERROR      equ 0x1F1
ATA_PORT_FEATURES   equ 0x1F1
ATA_PORT_SECCOUNT   equ 0x1F2
ATA_PORT_LBA_LO     equ 0x1F3
ATA_PORT_LBA_MID    equ 0x1F4
ATA_PORT_LBA_HI     equ 0x1F5
ATA_PORT_DRV_HEAD   equ 0x1F6
ATA_PORT_STATUS     equ 0x1F7
ATA_PORT_COMMAND    equ 0x1F7

; ATA command opcodes
ATA_CMD_READ_PIO    equ 0x20
ATA_CMD_WRITE_PIO   equ 0x30
ATA_CMD_CACHE_FLUSH equ 0xE7

; ATA status register flags
ATA_SR_BSY          equ 0x80
ATA_SR_DRDY         equ 0x40
ATA_SR_DF           equ 0x20
ATA_SR_DRQ          equ 0x08
ATA_SR_ERR          equ 0x01

; Sector 0 ToC layout constants
TOC_ENTRY_SIZE      equ 16
TOC_MAX_ENTRIES     equ 32
TOC_MAX_LOAD_BYTES  equ 4096

section .data
align 4
str_toc_hdr:
    db "===============================================================================", 10
    db " [ATA ToC] Sector 0 LBA28 Block/Extent Filesystem", 10
    db "===============================================================================", 10
    db " IDX  FILENAME    START-LBA   SIZE (BYTES)    SECTORS    RANGE", 10
    db "-------------------------------------------------------------------------------", 10, 0
str_toc_empty:
    db "  (No files found. Table of Contents is empty.)", 10, 0
str_toc_foot:
    db "-------------------------------------------------------------------------------", 10, 0
str_nl:
    db 10, 0

section .bss
align 16
global toc_buffer
global last_io_lba
global last_ata_status

toc_buffer:         resb 512
last_io_lba:        resd 1
last_ata_status:    resb 1
str_num_buf:        resb 16

section .text

global ata_lba28_wait_bsy
global ata_lba28_wait_drq
global ata_lba28_read_sectors
global ata_lba28_write_sectors
global fs_ata_save_file
global fs_ata_load_file
global fs_ata_list_toc

extern vga_puts
extern vga_putchar
extern vga_set_color

; 400ns status port delay
ata_400ns_delay:
    mov dx, ATA_PORT_STATUS
    in al, dx
    in al, dx
    in al, dx
    in al, dx
    ret

; Poll until ATA BSY clears
ata_lba28_wait_bsy:
    mov dx, ATA_PORT_STATUS
    mov ecx, 1000000
.poll_bsy:
    in al, dx
    mov [last_ata_status], al
    cmp al, 0xFF
    je .err_nodrive
    test al, ATA_SR_BSY
    jz .bsy_clear
    dec ecx
    jnz .poll_bsy
.err_nodrive:
    mov eax, 1
    ret
.bsy_clear:
    xor eax, eax
    ret

; Poll until BSY=0 and DRQ=1
ata_lba28_wait_drq:
    mov dx, ATA_PORT_STATUS
    mov ecx, 1000000
.poll_drq:
    in al, dx
    mov [last_ata_status], al
    cmp al, 0xFF
    je .err
    test al, ATA_SR_BSY
    jnz .next_poll
    test al, ATA_SR_ERR | ATA_SR_DF
    jnz .err
    test al, ATA_SR_DRQ
    jnz .drq_ready
.next_poll:
    dec ecx
    jnz .poll_drq
.err:
    mov eax, 1
    ret
.drq_ready:
    xor eax, eax
    ret

; Read sectors via rep insw
ata_lba28_read_sectors:
    push rbx
    push r12
    push r13
    push r14

    mov r12d, edi
    mov r13d, esi
    and r13d, 0xFF
    test r13d, r13d
    jz .read_done
    mov r14, rdx

.read_sector_loop:
    mov [last_io_lba], r12d

    call ata_lba28_wait_bsy
    test eax, eax
    jnz .read_fail

    ; Select primary master and LBA24..27
    mov eax, r12d
    shr eax, 24
    and al, 0x0F
    or al, 0xE0
    mov dx, ATA_PORT_DRV_HEAD
    out dx, al

    call ata_400ns_delay
    call ata_lba28_wait_bsy
    test eax, eax
    jnz .read_fail

    ; Program 1-sector LBA28 read
    mov al, 1
    mov dx, ATA_PORT_SECCOUNT
    out dx, al

    mov eax, r12d
    mov dx, ATA_PORT_LBA_LO
    out dx, al

    mov eax, r12d
    shr eax, 8
    mov dx, ATA_PORT_LBA_MID
    out dx, al

    mov eax, r12d
    shr eax, 16
    mov dx, ATA_PORT_LBA_HI
    out dx, al

    mov al, ATA_CMD_READ_PIO
    mov dx, ATA_PORT_COMMAND
    out dx, al

    call ata_400ns_delay
    call ata_lba28_wait_drq
    test eax, eax
    jnz .read_fail

    ; Transfer 256 words into RAM
    mov rdi, r14
    mov dx, ATA_PORT_DATA
    mov ecx, 256
    cld
    rep insw
    mov r14, rdi

    inc r12d
    dec r13d
    jnz .read_sector_loop

.read_done:
    xor eax, eax
    pop r14
    pop r13
    pop r12
    pop rbx
    ret

.read_fail:
    mov eax, -1
    pop r14
    pop r13
    pop r12
    pop rbx
    ret

; Write sectors via rep outsw
ata_lba28_write_sectors:
    push rbx
    push r12
    push r13
    push r14

    mov r12d, edi
    mov r13d, esi
    and r13d, 0xFF
    test r13d, r13d
    jz .write_done
    mov r14, rdx

.write_sector_loop:
    mov [last_io_lba], r12d

    call ata_lba28_wait_bsy
    test eax, eax
    jnz .write_fail

    ; Select primary master and LBA24..27
    mov eax, r12d
    shr eax, 24
    and al, 0x0F
    or al, 0xE0
    mov dx, ATA_PORT_DRV_HEAD
    out dx, al

    call ata_400ns_delay
    call ata_lba28_wait_bsy
    test eax, eax
    jnz .write_fail

    ; Program 1-sector LBA28 write
    mov al, 1
    mov dx, ATA_PORT_SECCOUNT
    out dx, al

    mov eax, r12d
    mov dx, ATA_PORT_LBA_LO
    out dx, al

    mov eax, r12d
    shr eax, 8
    mov dx, ATA_PORT_LBA_MID
    out dx, al

    mov eax, r12d
    shr eax, 16
    mov dx, ATA_PORT_LBA_HI
    out dx, al

    mov al, ATA_CMD_WRITE_PIO
    mov dx, ATA_PORT_COMMAND
    out dx, al

    call ata_400ns_delay
    call ata_lba28_wait_drq
    test eax, eax
    jnz .write_fail

    ; Transfer 256 words to disk
    mov rsi, r14
    mov dx, ATA_PORT_DATA
    mov ecx, 256
    cld
    rep outsw
    mov r14, rsi

    call ata_lba28_wait_bsy
    test eax, eax
    jnz .write_fail
    test byte [last_ata_status], ATA_SR_ERR | ATA_SR_DF
    jnz .write_fail

    inc r12d
    dec r13d
    jnz .write_sector_loop

    ; Flush disk write cache
    mov al, ATA_CMD_CACHE_FLUSH
    mov dx, ATA_PORT_COMMAND
    out dx, al
    call ata_400ns_delay
    call ata_lba28_wait_bsy
    test eax, eax
    jnz .write_fail

.write_done:
    xor eax, eax
    pop r14
    pop r13
    pop r12
    pop rbx
    ret

.write_fail:
    mov eax, -1
    pop r14
    pop r13
    pop r12
    pop rbx
    ret

; Save extent and update ToC
fs_ata_save_file:
    push rbx
    push r12
    push r13
    push r14
    push r15

    mov r12, rdi
    mov r13, rsi
    mov r14d, edx

    ; Validate file byte size
    test r14d, r14d
    jz .save_err_invalid
    cmp r14d, TOC_MAX_LOAD_BYTES
    ja .save_err_invalid

    ; Load Sector 0 ToC
    xor edi, edi
    mov esi, 1
    lea rdx, [toc_buffer]
    call ata_lba28_read_sectors
    test eax, eax
    jnz .save_err_io

    ; Compute required sector count
    mov eax, r14d
    add eax, 511
    shr eax, 9
    mov r15d, eax

    ; Scan all 32 ToC entries
    lea rbx, [toc_buffer]
    xor ecx, ecx
    xor r9, r9                  ; Matched entry pointer
    xor r10, r10                ; First free entry pointer
    mov esi, 1                  ; Next free LBA

.scan_toc_save:
    cmp byte [rbx], 0
    jne .entry_occupied

    test r10, r10
    jnz .next_slot
    mov r10, rbx
    jmp .next_slot

.entry_occupied:
    mov rax, [rbx]
    mov r8, [r12]
    cmp rax, r8
    jne .track_max_lba
    mov r9, rbx

.track_max_lba:
    mov eax, [rbx + 8]
    mov r8d, [rbx + 12]
    add r8d, 511
    shr r8d, 9
    add eax, r8d
    cmp eax, esi
    jbe .next_slot
    mov esi, eax

.next_slot:
    add rbx, TOC_ENTRY_SIZE
    inc ecx
    cmp ecx, TOC_MAX_ENTRIES
    jb .scan_toc_save

    ; Choose target slot and LBA
    test r9, r9
    jnz .reuse_or_relocate

    test r10, r10
    jz .save_err_full
    mov rbx, r10
    mov edi, esi
    jmp .write_extent

.reuse_or_relocate:
    mov rbx, r9
    mov eax, [rbx + 12]
    add eax, 511
    shr eax, 9
    cmp r15d, eax
    ja .alloc_new_lba
    mov edi, [rbx + 8]
    jmp .write_extent

.alloc_new_lba:
    mov edi, esi

.write_extent:
    push rbx
    push rdi
    mov esi, r15d
    mov rdx, r13
    call ata_lba28_write_sectors
    pop rdi
    pop rbx
    test eax, eax
    jnz .save_err_io

    ; Write metadata into ToC entry
    mov rax, [r12]
    mov [rbx], rax
    mov [rbx + 8], edi
    mov [rbx + 12], r14d

    ; Persist updated Sector 0 ToC
    xor edi, edi
    mov esi, 1
    lea rdx, [toc_buffer]
    call ata_lba28_write_sectors
    test eax, eax
    jnz .save_err_io

    xor eax, eax
    pop r15
    pop r14
    pop r13
    pop r12
    pop rbx
    ret

.save_err_invalid:
    mov eax, -1
    pop r15
    pop r14
    pop r13
    pop r12
    pop rbx
    ret

.save_err_full:
    mov eax, -2
    pop r15
    pop r14
    pop r13
    pop r12
    pop rbx
    ret

.save_err_io:
    mov eax, -3
    pop r15
    pop r14
    pop r13
    pop r12
    pop rbx
    ret

; Load file extent from ToC
fs_ata_load_file:
    push rbx
    push r12
    push r13

    mov r12, rdi
    mov r13, rsi

    ; Load Sector 0 ToC
    xor edi, edi
    mov esi, 1
    lea rdx, [toc_buffer]
    call ata_lba28_read_sectors
    test eax, eax
    jnz .load_fail

    lea rbx, [toc_buffer]
    xor ecx, ecx

.scan_toc_load:
    cmp byte [rbx], 0
    je .load_next_slot

    mov rax, [rbx]
    mov rdx, [r12]
    cmp rax, rdx
    je .load_match_found

.load_next_slot:
    add rbx, TOC_ENTRY_SIZE
    inc ecx
    cmp ecx, TOC_MAX_ENTRIES
    jb .scan_toc_load

    mov rax, -1
    pop r13
    pop r12
    pop rbx
    ret

.load_match_found:
    mov edi, [rbx + 8]
    mov r12d, [rbx + 12]

    ; Guard against oversized corrupted entries
    test r12d, r12d
    jz .load_fail
    cmp r12d, TOC_MAX_LOAD_BYTES
    ja .load_fail

    mov eax, r12d
    add eax, 511
    shr eax, 9
    mov esi, eax
    mov rdx, r13

    call ata_lba28_read_sectors
    test eax, eax
    jnz .load_fail

    mov eax, r12d
    pop r13
    pop r12
    pop rbx
    ret

.load_fail:
    mov rax, -1
    pop r13
    pop r12
    pop rbx
    ret

; Print all Sector 0 ToC entries
fs_ata_list_toc:
    push rbx
    push r12
    push r13
    push r14
    push r15

    xor edi, edi
    mov esi, 1
    lea rdx, [toc_buffer]
    call ata_lba28_read_sectors
    test eax, eax
    jz .toc_read_ok

    mov rdi, 0x0C
    xor rsi, rsi
    call vga_set_color
    lea rdi, [.str_io_err]
    call vga_puts
    mov rdi, 0x0F
    xor rsi, rsi
    call vga_set_color
    pop r15
    pop r14
    pop r13
    pop r12
    pop rbx
    ret

.str_io_err: db "Error: Could not read Table of Contents from ATA LBA 0!", 10, 0

.toc_read_ok:
    mov rdi, 0x0B
    xor rsi, rsi
    call vga_set_color
    lea rdi, [str_toc_hdr]
    call vga_puts

    mov rdi, 0x0F
    xor rsi, rsi
    call vga_set_color

    lea rbx, [toc_buffer]
    xor r12d, r12d
    xor r13d, r13d

.toc_entry_loop:
    cmp byte [rbx], 0
    je .toc_loop_next

    inc r13d

    ; Print slot index
    mov rdi, '['
    call vga_putchar
    mov eax, r12d
    call print_dec2
    mov rdi, ']'
    call vga_putchar
    mov rdi, ' '
    call vga_putchar
    mov rdi, ' '
    call vga_putchar

    ; Print 8-byte ASCII filename
    mov rdi, 0x0A
    xor rsi, rsi
    call vga_set_color
    xor r14d, r14d
.name_loop:
    movzx rdi, byte [rbx + r14]
    test dil, dil
    jnz .print_char
    mov dil, ' '
.print_char:
    call vga_putchar
    inc r14d
    cmp r14d, 8
    jb .name_loop

    mov rdi, 0x0F
    xor rsi, rsi
    call vga_set_color
    mov rdi, ' '
    call vga_putchar
    mov rdi, ' '
    call vga_putchar

    ; Print start LBA hex
    lea rdi, [.str_hex_prefix]
    call vga_puts
    mov eax, [rbx + 8]
    call print_hex32
    mov rdi, ' '
    call vga_putchar
    mov rdi, ' '
    call vga_putchar

    ; Print byte size
    mov eax, [rbx + 12]
    call print_dec_padded
    mov rdi, ' '
    call vga_putchar
    mov rdi, ' '
    call vga_putchar

    ; Print sector count
    mov eax, [rbx + 12]
    add eax, 511
    shr eax, 9
    mov r15d, eax
    call print_dec_padded
    mov rdi, ' '
    call vga_putchar
    mov rdi, ' '
    call vga_putchar

    ; Print sector LBA range
    mov eax, [rbx + 8]
    call print_dec
    lea rdi, [.str_range_sep]
    call vga_puts
    mov eax, [rbx + 8]
    add eax, r15d
    test r15d, r15d
    jz .skip_dec
    dec eax
.skip_dec:
    call print_dec
    lea rdi, [str_nl]
    call vga_puts

.toc_loop_next:
    add rbx, TOC_ENTRY_SIZE
    inc r12d
    cmp r12d, TOC_MAX_ENTRIES
    jb .toc_entry_loop

    test r13d, r13d
    jnz .toc_show_footer

    mov rdi, 0x0E
    xor rsi, rsi
    call vga_set_color
    lea rdi, [str_toc_empty]
    call vga_puts

.toc_show_footer:
    mov rdi, 0x0B
    xor rsi, rsi
    call vga_set_color
    lea rdi, [str_toc_foot]
    call vga_puts
    mov rdi, 0x0F
    xor rsi, rsi
    call vga_set_color

    pop r15
    pop r14
    pop r13
    pop r12
    pop rbx
    ret

.str_hex_prefix: db "0x", 0
.str_range_sep:  db "..", 0

; Print 8-digit hex from EAX
print_hex32:
    push rbx
    mov edx, eax
    mov ecx, 8
.h_loop:
    rol edx, 4
    mov al, dl
    and al, 0x0F
    cmp al, 9
    jbe .d_digit
    add al, 'A' - 10 - '0'
.d_digit:
    add al, '0'
    movzx rdi, al
    push rcx
    push rdx
    call vga_putchar
    pop rdx
    pop rcx
    dec ecx
    jnz .h_loop
    pop rbx
    ret

; Print 2-digit decimal from EAX
print_dec2:
    push rbx
    xor edx, edx
    mov ecx, 10
    div ecx
    mov ebx, edx
    add al, '0'
    movzx rdi, al
    call vga_putchar
    mov al, bl
    add al, '0'
    movzx rdi, al
    call vga_putchar
    pop rbx
    ret

; Print decimal integer from EAX
print_dec:
    push rbx
    lea rbx, [str_num_buf + 15]
    mov byte [rbx], 0
    mov ecx, 10
.dec_loop:
    xor edx, edx
    div ecx
    add dl, '0'
    dec rbx
    mov [rbx], dl
    test eax, eax
    jnz .dec_loop
    mov rdi, rbx
    call vga_puts
    pop rbx
    ret

; Print right-aligned 8-wide decimal
print_dec_padded:
    push rbx
    push r12
    push r13
    lea rbx, [str_num_buf + 15]
    mov byte [rbx], 0
    mov ecx, 10
    xor r12d, r12d
.pdec_loop:
    xor edx, edx
    div ecx
    add dl, '0'
    dec rbx
    mov [rbx], dl
    inc r12d
    test eax, eax
    jnz .pdec_loop

    mov eax, 8
    sub eax, r12d
    jbe .pdec_out
    mov r13d, eax
.pad_sp:
    mov rdi, ' '
    call vga_putchar
    dec r13d
    jnz .pad_sp

.pdec_out:
    mov rdi, rbx
    call vga_puts
    pop r13
    pop r12
    pop rbx
    ret
