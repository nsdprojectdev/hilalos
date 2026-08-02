;==============================================================================
; HilalOS Legacy BIOS Stage 2 - Single flat binary at 0x10000
; 1. Protected mode (ATA PIO kernel load to 0x100000)
; 2. Long mode setup (page tables at 0x200000)
; 3. Jump to kernel
;==============================================================================
    BITS 16
    ORG 0x10000

start_16:
    cli
    xor ax, ax
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov sp, 0x10000 - 16
    mov [boot_drive], dl

    ; Enable A20
    in al, 0x92
    or al, 2
    out 0x92, al

    ; Load GDT
    mov si, gdt_ptr
    o32 lgdt [cs:si]

    ; Enter protected mode
    mov eax, cr0
    or al, 1
    mov cr0, eax

    ; Far jump via stack: push CS first, then EIP high, then EIP low
    push 0x08                   ; CS selector
    push 0x0001                 ; EIP high word
    push pmode_entry            ; EIP low word
    o32 retf

    BITS 32
pmode_entry:
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov esp, 0x10000 - 16

    ; ------ Load kernel via ATA PIO ------
    mov edi, 0x100000
    mov esi, 64
    mov edx, 192
    call ata_read_pm
    test eax, eax
    jnz disk_err_pm

    ; ------ Set up long mode ------
    ; Enable PAE
    mov eax, cr4
    or eax, 0x20
    mov cr4, eax

    ; PML4 at 0x200000
    mov edi, 0x200000
    mov cr3, edi
    mov dword [edi], 0x201003
    mov dword [edi+4], 0
    mov ecx, 511
    xor eax, eax
    add edi, 8
    rep stosd

    ; PDPT at 0x201000: 512 entries
    mov edi, 0x201000
    mov eax, 0x202003
    mov ecx, 512
.pt_loop:
    mov dword [edi], eax
    mov dword [edi+4], 0
    add eax, 0x1000
    add edi, 8
    dec ecx
    jnz .pt_loop

    ; PD entries for 4GB (2MB pages) at 0x202000
    mov edi, 0x202000
    mov eax, 0x83
    mov ecx, 2048
.pd_loop:
    mov dword [edi], eax
    mov dword [edi+4], 0
    add eax, 0x200000
    add edi, 8
    dec ecx
    jnz .pd_loop

    ; Enable long mode
    mov ecx, 0xC0000080
    rdmsr
    or eax, 0x100
    wrmsr

    ; Enable paging
    mov eax, cr0
    or eax, 0x80010000
    mov cr0, eax

    ; retf in 32-bit mode: push CS first, then EIP
    push 0x18
    push lmode_entry
    retf

    BITS 64
lmode_entry:
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov rsp, 0x10000 - 16
    cld

    ; Verify HBO header at 0x100000
    mov rdi, 0x100000
    mov eax, [rdi]
    cmp eax, 0x014F4248
    je hbo_ok
    mov rsi, msg_bad
    call serial_puts
    jmp halt

hbo_ok:
    mov eax, [rdi + 16]        ; kernel_size
    mov ecx, [rdi + 20]        ; bss_size

    ; Copy kernel data from 0x100024 (after 36-byte header) to 0x100000
    mov rsi, 0x100024
    mov rdi, 0x100000
    mov rdx, rax
    shr rdx, 3
.cp:
    mov r8, [rsi]
    mov [rdi], r8
    add rsi, 8
    add rdi, 8
    dec rdx
    jnz .cp

    ; Zero BSS
    mov rdi, 0x100000
    add rdi, rax
    xor eax, eax
    rep stosb

    ; Build fake bit_table at 0x500000 for BIOS boot
    ; bit_table layout:
    ;   magic(8) version(8) fb(24) mmap(32) cpu(32) acpi(16) boot(16) reserved(47*8)
    ;   fb = u64 addr, u32 width, u32 height, u32 pitch, u16 bpp, u16 format
    ;   mmap starts at offset 40 = 0x28

    mov rdi, 0x500000
    xor eax, eax
    mov ecx, 64               ; 512 bytes / 8 qwords = 64
    rep stosq                  ; zero the whole bit_table

    ; Set magic = "HILA" (0x414C4948)
    mov qword [0x500000], 0x414C4948

    ; Set version = 1
    mov qword [0x500008], 1

    ; Build minimal memory map: 1 entry at 0x510000
    ; Memory map entry format (48 bytes each):
    ;   offset 0: u32 type (7 = usable)
    ;   offset 8: u64 base
    ;   offset 24: u64 pages

    mov qword [0x510000], 7       ; type = 7 (conventional)
    mov qword [0x510008], 0x1000000  ; base = 16MB
    mov qword [0x510018], 0x1F000    ; pages = 0x1F000 (= 508MB / 4K)

    ; Fill MemoryMapInfo (at bit_table offset 0x28 = 40)
    mov qword [0x500028], 0x510000   ; mmap.addr
    mov qword [0x500030], 48         ; mmap.size = 48 bytes
    mov qword [0x500038], 48         ; mmap.entry_size = 48
    mov qword [0x500040], 1          ; mmap.entry_count = 1

    ; Jump to kernel with bit_table pointer
    mov rdi, 0x500000
    mov rax, 0x100000
    jmp rax

    BITS 32
; ATA PIO read in protected mode: edi=buffer, esi=LBA, edx=sectors
ata_read_pm:
    push edi
    push esi
    push edx
    push ebx
    push ebp

    mov ebx, esi
    mov ebp, edx               ; sector count in ebp (not ecx)

.next_sector:
    ; Wait for BSY clear
    mov dx, 0x1F7
    push ebp
    mov ebp, 0xFFFFFF
.wait_bsy:
    in al, dx
    test al, 0x80
    jz .bsy_done
    dec ebp
    jnz .wait_bsy
    pop ebp
    jmp .read_err
.bsy_done:
    pop ebp

    ; Set drive/head
    mov dx, 0x1F6
    mov al, 0xE0
    push ebx
    shr ebx, 24
    and ebx, 0x0F
    or al, bl
    out dx, al
    pop ebx

    mov dx, 0x1F2
    mov al, 1
    out dx, al

    mov dx, 0x1F3
    mov al, bl
    out dx, al

    mov dx, 0x1F4
    mov al, bh
    out dx, al

    mov dx, 0x1F5
    push ebx
    shr ebx, 16
    mov al, bl
    out dx, al
    pop ebx

    mov dx, 0x1F7
    mov al, 0x20
    out dx, al

    ; Wait for data ready
    push ebp
    mov ebp, 0xFFFFFF
.wait_drq:
    in al, dx
    test al, 0x80
    jnz .wait_drq
    test al, 0x01
    jnz .drq_err
    test al, 0x08
    jnz .drq_ready
    dec ebp
    jnz .wait_drq
.drq_err:
    pop ebp
    jmp .read_err
.drq_ready:
    pop ebp

    ; Read 256 words (512 bytes)
    mov dx, 0x1F0
    mov cx, 256
    rep insw

    inc ebx
    dec ebp
    jnz .next_sector

    xor eax, eax
    pop ebp
    pop ebx
    pop edx
    pop esi
    pop edi
    ret

.read_err:
    mov eax, 1
    pop ebp
    pop ebx
    pop edx
    pop esi
    pop edi
    ret

disk_err_pm:
    mov esi, msg_disk
    call print_pm
    jmp halt

; 32-bit print to serial
print_pm:
    push eax
    push edx
.l:
    lodsb
    or al, al
    jz .d
    mov dx, 0x3F8
    out dx, al
    jmp .l
.d:
    pop edx
    pop eax
    ret

    BITS 64
; 64-bit serial helpers
serial_putc:
    push rax
    push rdx
    mov dx, 0x3FD
.w:
    in al, dx
    and al, 0x20
    jz .w
    pop rdx
    pop rax
    mov dx, 0x3F8
    out dx, al
    ret

serial_puts:
    lodsb
    or al, al
    jz .d
    call serial_putc
    jmp serial_puts
.d: ret

halt:
    cli
    hlt
    jmp halt

; Data
boot_drive db 0
msg_disk   db "DISK ERR", 0
msg_bad    db "BAD HBO", 0




; GDT
align 16
gdt:
    dq 0                           ; 0x00 null
    dq 0x00CF9A000000FFFF          ; 0x08 32-bit code, ring 0
    dq 0x00CF92000000FFFF          ; 0x10 data, ring 0
    dq 0x00209A0000000000          ; 0x18 64-bit code, ring 0
gdt_end:

gdt_ptr:
    dw gdt_end - gdt - 1
    dd gdt

; Pad to fill LBAs 1-63
    times 63*512 - ($ - $$) db 0
