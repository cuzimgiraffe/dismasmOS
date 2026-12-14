; 32-bit ATA PIO LBA28 extent filesystem

[BITS 32]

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
str_toc_hdr_32:
    db "===============================================================================", 10
    db " [ATA ToC] Sector 0 LBA28 Block/Extent Filesystem (x86 32-Bit PM)", 10
    db "===============================================================================", 10
    db " IDX  FILENAME    START-LBA   SIZE (BYTES)    SECTORS    RANGE", 10
    db "-------------------------------------------------------------------------------", 10, 0
str_toc_empty_32:
    db "  (No files found. Table of Contents is empty.)", 10, 0
str_toc_foot_32:
    db "-------------------------------------------------------------------------------", 10, 0
str_nl_32:
    db 10, 0

section .bss
align 16
global toc_buffer_32
global last_io_lba_32
global last_ata_status_32

toc_buffer_32:      resb 512
last_io_lba_32:     resd 1
last_ata_status_32: resb 1
num_buf_32:         resb 16

section .text

global ata_wait_bsy_32
global ata_wait_drq_32
global ata_read_sectors_32
global ata_write_sectors_32
global fs_ata_save_file_32
global fs_ata_load_file_32
global fs_ata_list_toc_32

extern vga_puts
extern vga_putchar
extern vga_set_color

; 400ns status port delay
ata_400ns_delay_32:
    mov dx, ATA_PORT_STATUS
    in al, dx
    in al, dx
    in al, dx
    in al, dx
    ret

; Poll until ATA BSY clears
ata_wait_bsy_32:
    mov dx, ATA_PORT_STATUS
    mov ecx, 1000000
.poll_bsy:
    in al, dx
    mov [last_ata_status_32], al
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
ata_wait_drq_32:
    mov dx, ATA_PORT_STATUS
    mov ecx, 1000000
.poll_drq:
    in al, dx
    mov [last_ata_status_32], al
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
ata_read_sectors_32:
    push ebp
    mov ebp, esp
    push ebx
    push esi
    push edi

    mov ebx, [ebp + 8]
    movzx ecx, byte [ebp + 12]
    test ecx, ecx
    jz .read_done_32
    mov edi, [ebp + 16]

.sector_loop_rd:
    mov [last_io_lba_32], ebx

    call ata_wait_bsy_32
    test eax, eax
    jnz .read_fail_32

    mov eax, ebx
    shr eax, 24
    and al, 0x0F
    or al, 0xE0
    mov dx, ATA_PORT_DRV_HEAD
    out dx, al

    call ata_400ns_delay_32
    call ata_wait_bsy_32
    test eax, eax
    jnz .read_fail_32

    mov al, 1
    mov dx, ATA_PORT_SECCOUNT
    out dx, al

    mov eax, ebx
    mov dx, ATA_PORT_LBA_LO
    out dx, al

    mov eax, ebx
    shr eax, 8
    mov dx, ATA_PORT_LBA_MID
    out dx, al

    mov eax, ebx
    shr eax, 16
    mov dx, ATA_PORT_LBA_HI
    out dx, al

    mov al, ATA_CMD_READ_PIO
    mov dx, ATA_PORT_COMMAND
    out dx, al

    call ata_400ns_delay_32
    call ata_wait_drq_32
    test eax, eax
    jnz .read_fail_32

    push ecx
    mov dx, ATA_PORT_DATA
    mov ecx, 256
    cld
    rep insw
    pop ecx

    inc ebx
    dec ecx
    jnz .sector_loop_rd

.read_done_32:
    xor eax, eax
    pop edi
    pop esi
    pop ebx
    pop ebp
    ret

.read_fail_32:
    mov eax, -1
    pop edi
    pop esi
    pop ebx
    pop ebp
    ret

; Write sectors via rep outsw
ata_write_sectors_32:
    push ebp
    mov ebp, esp
    push ebx
    push esi
    push edi

    mov ebx, [ebp + 8]
    movzx ecx, byte [ebp + 12]
    test ecx, ecx
    jz .write_done_32
    mov esi, [ebp + 16]

.sector_loop_wr:
    mov [last_io_lba_32], ebx

    call ata_wait_bsy_32
    test eax, eax
    jnz .write_fail_32

    mov eax, ebx
    shr eax, 24
    and al, 0x0F
    or al, 0xE0
    mov dx, ATA_PORT_DRV_HEAD
    out dx, al

    call ata_400ns_delay_32
    call ata_wait_bsy_32
    test eax, eax
    jnz .write_fail_32

    mov al, 1
    mov dx, ATA_PORT_SECCOUNT
    out dx, al

    mov eax, ebx
    mov dx, ATA_PORT_LBA_LO
    out dx, al

    mov eax, ebx
    shr eax, 8
    mov dx, ATA_PORT_LBA_MID
    out dx, al

    mov eax, ebx
    shr eax, 16
    mov dx, ATA_PORT_LBA_HI
    out dx, al

    mov al, ATA_CMD_WRITE_PIO
    mov dx, ATA_PORT_COMMAND
    out dx, al

    call ata_400ns_delay_32
    call ata_wait_drq_32
    test eax, eax
    jnz .write_fail_32

    push ecx
    mov dx, ATA_PORT_DATA
    mov ecx, 256
    cld
    rep outsw
    pop ecx

    call ata_wait_bsy_32
    test eax, eax
    jnz .write_fail_32
    test byte [last_ata_status_32], ATA_SR_ERR | ATA_SR_DF
    jnz .write_fail_32

    inc ebx
    dec ecx
    jnz .sector_loop_wr

    ; Flush disk write cache
    mov al, ATA_CMD_CACHE_FLUSH
    mov dx, ATA_PORT_COMMAND
    out dx, al
    call ata_400ns_delay_32
    call ata_wait_bsy_32
    test eax, eax
    jnz .write_fail_32

.write_done_32:
    xor eax, eax
    pop edi
    pop esi
    pop ebx
    pop ebp
    ret

.write_fail_32:
    mov eax, -1
    pop edi
    pop esi
    pop ebx
    pop ebp
    ret

; Save file extent and ToC
fs_ata_save_file_32:
    push ebp
    mov ebp, esp
    sub esp, 8                  ; Local match/free pointers
    push ebx
    push esi
    push edi

    mov edx, [ebp + 16]
    test edx, edx
    jz .save_err_32
    cmp edx, TOC_MAX_LOAD_BYTES
    ja .save_err_32

    ; Load Sector 0 ToC
    push toc_buffer_32
    push 1
    push 0
    call ata_read_sectors_32
    add esp, 12
    test eax, eax
    jnz .save_err_32

    mov dword [ebp - 4], 0      ; Matched entry pointer
    mov dword [ebp - 8], 0      ; Free entry pointer
    mov esi, toc_buffer_32
    xor ecx, ecx
    mov ebx, 1

.scan_save_32:
    cmp byte [esi], 0
    jne .occ_32
    cmp dword [ebp - 8], 0
    jne .next_s_32
    mov [ebp - 8], esi
    jmp .next_s_32

.occ_32:
    mov eax, [esi]
    mov edi, [ebp + 8]
    cmp eax, [edi]
    jne .chk_max_32
    mov eax, [esi + 4]
    cmp eax, [edi + 4]
    jne .chk_max_32
    mov [ebp - 4], esi

.chk_max_32:
    mov eax, [esi + 8]
    mov edi, [esi + 12]
    add edi, 511
    shr edi, 9
    add eax, edi
    cmp eax, ebx
    jbe .next_s_32
    mov ebx, eax

.next_s_32:
    add esi, TOC_ENTRY_SIZE
    inc ecx
    cmp ecx, TOC_MAX_ENTRIES
    jb .scan_save_32

    ; Compute new sector count
    mov eax, [ebp + 16]
    add eax, 511
    shr eax, 9
    mov edi, eax

    mov esi, [ebp - 4]
    test esi, esi
    jnz .reuse_or_reloc_32

    mov esi, [ebp - 8]
    test esi, esi
    jz .save_err_32
    jmp .do_write_32

.reuse_or_reloc_32:
    mov eax, [esi + 12]
    add eax, 511
    shr eax, 9
    cmp edi, eax
    ja .do_write_32
    mov ebx, [esi + 8]

.do_write_32:
    push dword [ebp + 12]
    push edi
    push ebx
    call ata_write_sectors_32
    add esp, 12
    test eax, eax
    jnz .save_err_32

    ; Update ToC slot metadata
    mov edi, [ebp + 8]
    mov eax, [edi]
    mov [esi], eax
    mov eax, [edi + 4]
    mov [esi + 4], eax
    mov [esi + 8], ebx
    mov eax, [ebp + 16]
    mov [esi + 12], eax

    push toc_buffer_32
    push 1
    push 0
    call ata_write_sectors_32
    add esp, 12
    test eax, eax
    jnz .save_err_32

    xor eax, eax
    pop edi
    pop esi
    pop ebx
    mov esp, ebp
    pop ebp
    ret

.save_err_32:
    mov eax, -1
    pop edi
    pop esi
    pop ebx
    mov esp, ebp
    pop ebp
    ret

; Load file extent from ToC
fs_ata_load_file_32:
    push ebp
    mov ebp, esp
    push ebx
    push esi
    push edi

    push toc_buffer_32
    push 1
    push 0
    call ata_read_sectors_32
    add esp, 12
    test eax, eax
    jnz .load_err_32

    mov esi, toc_buffer_32
    xor ecx, ecx

.scan_load_32:
    cmp byte [esi], 0
    je .next_ld_32

    mov edi, [ebp + 8]
    mov eax, [esi]
    cmp eax, [edi]
    jne .next_ld_32
    mov eax, [esi + 4]
    cmp eax, [edi + 4]
    je .match_load_32

.next_ld_32:
    add esi, TOC_ENTRY_SIZE
    inc ecx
    cmp ecx, TOC_MAX_ENTRIES
    jb .scan_load_32

.load_err_32:
    mov eax, -1
    pop edi
    pop esi
    pop ebx
    pop ebp
    ret

.match_load_32:
    mov ebx, [esi + 8]
    mov edi, [esi + 12]
    test edi, edi
    jz .load_err_32
    cmp edi, TOC_MAX_LOAD_BYTES
    ja .load_err_32

    mov eax, edi
    add eax, 511
    shr eax, 9

    push edi
    push dword [ebp + 12]
    push eax
    push ebx
    call ata_read_sectors_32
    add esp, 12
    pop edi
    test eax, eax
    jnz .load_err_32

    mov eax, edi
    pop edi
    pop esi
    pop ebx
    pop ebp
    ret

; Print Sector 0 ToC entries
fs_ata_list_toc_32:
    push ebp
    mov ebp, esp
    push ebx
    push esi
    push edi

    push toc_buffer_32
    push 1
    push 0
    call ata_read_sectors_32
    add esp, 12
    test eax, eax
    jz .list_ok_32
    pop edi
    pop esi
    pop ebx
    pop ebp
    ret

.list_ok_32:
    push 0
    push 0x0B
    call vga_set_color
    add esp, 8

    push str_toc_hdr_32
    call vga_puts
    add esp, 4

    mov esi, toc_buffer_32
    xor ebx, ebx
    xor edx, edx

.entry_loop_32:
    cmp byte [esi], 0
    je .skip_ent_32

    inc edx
    push edx

    push '['
    call vga_putchar
    add esp, 4

    mov eax, ebx
    call print_dec2_32

    push ']'
    call vga_putchar
    add esp, 4

    push ' '
    call vga_putchar
    add esp, 4
    push ' '
    call vga_putchar
    add esp, 4

    ; Print 8-byte ASCII name
    xor ecx, ecx
.pr_name_32:
    movzx eax, byte [esi + ecx]
    test al, al
    jnz .ch_ok_32
    mov al, ' '
.ch_ok_32:
    push ecx
    push eax
    call vga_putchar
    add esp, 4
    pop ecx
    inc ecx
    cmp ecx, 8
    jb .pr_name_32

    push ' '
    call vga_putchar
    add esp, 4
    push ' '
    call vga_putchar
    add esp, 4

    mov eax, [esi + 8]
    call print_hex32_32

    push ' '
    call vga_putchar
    add esp, 4
    push ' '
    call vga_putchar
    add esp, 4

    mov eax, [esi + 12]
    call print_dec_32

    push str_nl_32
    call vga_puts
    add esp, 4

    pop edx

.skip_ent_32:
    add esi, TOC_ENTRY_SIZE
    inc ebx
    cmp ebx, TOC_MAX_ENTRIES
    jb .entry_loop_32

    pop edi
    pop esi
    pop ebx
    pop ebp
    ret

; Print 8-digit hex from EAX
print_hex32_32:
    push ebx
    mov edx, eax
    mov ecx, 8
.h_lp:
    rol edx, 4
    mov al, dl
    and al, 0x0F
    cmp al, 9
    jbe .d_dg
    add al, 'A' - 10 - '0'
.d_dg:
    add al, '0'
    movzx eax, al
    push ecx
    push edx
    push eax
    call vga_putchar
    add esp, 4
    pop edx
    pop ecx
    dec ecx
    jnz .h_lp
    pop ebx
    ret

; Print 2-digit decimal from EAX
print_dec2_32:
    xor edx, edx
    mov ecx, 10
    div ecx
    push edx
    add al, '0'
    movzx eax, al
    push eax
    call vga_putchar
    add esp, 4
    pop edx
    add dl, '0'
    movzx edx, dl
    push edx
    call vga_putchar
    add esp, 4
    ret

; Print decimal integer from EAX
print_dec_32:
    push ebx
    lea ebx, [num_buf_32 + 15]
    mov byte [ebx], 0
    mov ecx, 10
.dc_lp:
    xor edx, edx
    div ecx
    add dl, '0'
    dec ebx
    mov [ebx], dl
    test eax, eax
    jnz .dc_lp
    push ebx
    call vga_puts
    add esp, 4
    pop ebx
    ret
