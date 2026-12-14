;==============================================================================
; HilalOS Legacy BIOS Stage 2 - Single flat binary at 0x10000
; v2: EDD (AH=42h) loads with CHS fallback (USB-HDD safe)
;==============================================================================
    BITS 16
    ORG 0x10000
%define PAINT_STG2 1

%macro VGAMARK 2
    push es
    push ax
    mov ax, 0xB800
    mov es, ax
    pop ax
    mov byte [es:%1], %2
    mov byte [es:%1+1], 0x0F
    pop es
%endmacro

start_16:
    cli
    xor ax, ax
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov sp, 0x10000 - 16
    mov [boot_drive], dl
%ifdef PAINT_STG2
    mov ax, 0xB800
    mov es, ax
    mov di, 160
    mov ax, 0x0F53
    stosw
    mov ax, 0x0F32
    stosw
    mov ax, 0x0F4F
    stosw
    mov ax, 0x0F4B
    stosw
    xor ax, ax
    mov es, ax
%endif

    VGAMARK 0x000A, 'P'

    ; ---- ladder counter in CMOS 0x0F (outside AMI checksum range) ----
    mov al, 0x0F
    out 0x70, al
    in al, 0x71
    cmp al, 1
    jb .cnt_one
    cmp al, 16
    jae .cnt_one
    inc al
    jmp .cnt_wr
.cnt_one:
    mov al, 1
.cnt_wr:
    push ax
    mov al, 0x0F
    out 0x70, al
    pop ax
    out 0x71, al
    push es
    push ax
    mov ax, 0xB800
    mov es, ax
    pop ax
    add al, 0x30
    mov ah, 0x0F
    mov [es:0xF00], ax
    pop es
    VGAMARK 0x000C, 'Q'

    ; Enable A20
    in al, 0x92
    or al, 2
    out 0x92, al
    VGAMARK 0x000E, 'R'

    ; ---- VESA VBE: linear framebuffer for GUI (optional, silent fail) ----
    mov dword [0x6300], 0
    mov dword [0x6304], 0
    mov dword [0x6308], 0
    mov dword [0x630C], 0
    mov dword [0x6310], 0
%if 0
    mov ax, 0x4F00
    mov di, 0x6000
    int 0x10
    cmp ax, 0x004F
    jne .vbe_done
    cmp dword [0x6000], 0x41534556  ; "VESA"
    jne .vbe_done
    mov ax, [0x6010]                ; VideoModePtr segment
    mov es, ax
    mov si, [0x600E]                ; offset
    mov dx, 64                      ; max modes to try
.vbe_walk:
    mov cx, [es:si]
    cmp cx, 0xFFFF
    je .vbe_done
    add si, 2
    push es
    push si
    push dx
    xor ax, ax
    mov es, ax                      ; vbe_try_mode needs es=0
    call vbe_try_mode
    pop dx
    pop si
    pop es
    jnc .vbe_done                   ; CF=0 -> mode set, done
    dec dx
    jnz .vbe_walk
.vbe_done:
%endif
    xor ax, ax
    mov es, ax
    mov ds, ax

    ; ---- Drive geometry (AH=08) for CHS fallback ----
    mov dl, [boot_drive]
    mov ah, 0x08
    int 0x13
    push ax
    xor ax, ax
    mov ds, ax
    pop ax
    VGAMARK 0x0010, 'T'
    xor ax, ax
    mov al, cl
    and al, 0x3F
    mov [spt_w], ax
    mov al, dh
    inc ax
    mov [heads_w], ax
    cmp word [spt_w], 0
    jne .gok
    mov word [spt_w], 63
    mov word [heads_w], 255
.gok:

    ; ---- E820 capture: raw 24B entries to 0x8000, count at 0x7FF0 ----
    VGAMARK 0x0012, 'U'
    mov dword [0x7FF0], 0
    xor ax, ax
    mov es, ax
    mov di, 0x8000
    xor ebx, ebx
.e820_next:
    mov eax, 0xE820
    mov edx, 0x534D4150
    mov ecx, 24
    int 0x15
    jc .e820_done
    cmp eax, 0x534D4150
    jne .e820_done
    cmp ecx, 20
    jb .e820_skip
    mov eax, [es:di+16]
    test eax, eax
    jz .e820_skip
    cmp dword [0x7FF0], 24
    jae .e820_done
    inc dword [0x7FF0]
    add di, 24
.e820_skip:
    test ebx, ebx
    jnz .e820_next
.e820_done:
    push ax
    xor ax, ax
    mov ds, ax
    pop ax
    VGAMARK 0x0014, 'V'

    ; ---- E marker: E = E820 ok, e = fallback (direct VRAM) ----
    mov al, 'E'
    cmp dword [0x7FF0], 0
    jne .e_ok
    mov al, 'e'
.e_ok:
    mov ah, 0x0F
    push es
    push ax
    mov ax, 0xB800
    mov es, ax
    pop ax
    mov [es:0x0028], ax
    pop es

    VGAMARK 0x0016, 'W'
    ; ---- Boot counter (LBA 639): >=3 failed boots -> backup slot ----
    mov byte [0x7000], 0            ; default primary if read fails
    mov word [lba_w], 639
    mov word [cnt_w], 1
    mov dword [buf_lin], 0x7000
    call k_load
    VGAMARK 0x0018, 'X'
    mov word [k_lba_slot], 64
    cmp byte [0x7000], 3
    jb .kslot
    mov word [k_lba_slot], 351
.kslot:
    VGAMARK 0x001A, 'Y'
    mov ax, [k_lba_slot]
    cmp ax, 351
    je .prb
    mov al, 'A'
    jmp .prc
.prb:
    mov al, 'B'
.prc:
    mov ah, 0x0F
    push es
    push ax
    mov ax, 0xB800
    mov es, ax
    pop ax
    mov [es:0x002C], ax
    pop es
    VGAMARK 0x001C, 'Z'
    VGAMARK 0x002E, 'C'
    VGAMARK 0x0F18, 'c'
    ; ---- Load kernel: 575 sectors (full HDD slot) ----
    mov di, [k_lba_slot]
    mov [lba_w], di
    mov word [cnt_w], 575
    mov dword [buf_lin], 0x40000
    VGAMARK 0x0032, 'L'
    call k_load
    jc k_fail
    VGAMARK 0x0036, 'N'
    push ax
    xor ax, ax
    mov ds, ax
    pop ax
    push es
    mov ax, 0x9000  ; LOWMEM_STAGE2_MAGIC_ADDR (include/lowmem.h)
    mov es, ax
    mov word [es:0x0000], 0x4B53  ; SK magic for pmode stage (clear of kernel staging at 0x40000..0x7FE00)
    pop es
    VGAMARK 0x0038, 'S'
    ; ---- Validate HBO magic at 0x40000 ("HBO\x01") ----
    push ds
    mov ax, 0x4000
    mov ds, ax
    mov eax, [0x0000]
    pop ds
    VGAMARK 0x003A, 'R'
    cmp eax, 0x014F4248
    je k_ok
    VGAMARK 0x0034, 'F'
    ; bad image: try the other slot once, then reboot
    cmp byte [0x7001], 1
    je k_fail
    mov byte [0x7001], 1
    mov ax, [k_lba_slot]
    cmp ax, 351
    je .use_primary
    mov word [k_lba_slot], 351
    jmp .kslot
.use_primary:
    mov word [k_lba_slot], 64
    jmp .kslot
k_fail:
    mov al, 'K'
    mov ah, 0x0F
    push es
    push ax
    mov ax, 0xB800
    mov es, ax
    pop ax
    mov [es:0x0030], ax
    pop es
    int 0x19                       ; reboot on disk error
k_ok:
    VGAMARK 0x001E, 'k'
    VGAMARK 0x0F1A, 'D'

    ; Load GDT
    mov si, gdt_ptr
    o32 lgdt [cs:si]
    VGAMARK 0x0020, 'g'
    VGAMARK 0x0F1C, 'F'

    ; Enter protected mode
    VGAMARK 0x0F1E, 'H'
    VGAMARK 0x0022, 'h'
    mov eax, cr0
    or al, 1
    mov cr0, eax

    push 0x08
    push 0x0001
    push pmode_entry
    o32 retf

; ---- vbe_try_mode: CX=mode. CF=0 ok (result stored), CF=1 fail ----
vbe_try_mode:
    mov [0x6320], cx
    push ax
    push bx
    push di
    push es
    push ds
    xor ax, ax
    mov ds, ax
    mov di, 0x6200
    mov cx, 128
    xor ax, ax
    rep stosw
    mov ax, 0x4F01
    mov cx, [0x6320]
    mov di, 0x6200
    int 0x10
    cmp ax, 0x004F
    jne .vt_fail
    cmp byte [0x6219], 32           ; BitsPerPixel
    jne .vt_fail
    cmp byte [0x621B], 6            ; MemoryModel direct color
    jne .vt_fail
    cmp word [0x6212], 800          ; XResolution >= 800
    jb .vt_fail
    mov eax, [0x6228]               ; PhysBasePtr
    test eax, eax
    jz .vt_fail
    mov [0x6300], eax
    movzx ebx, word [0x6212]
    mov [0x6304], ebx
    movzx ebx, word [0x6214]
    mov [0x6308], ebx
    movzx ebx, byte [0x6219]
    mov [0x630C], ebx
    movzx ebx, word [0x6210]
    mov [0x6310], ebx
    mov ax, 0x4F02
    mov bx, [0x6320]
    or bx, 0x4000
    int 0x10
    cmp ax, 0x004F
    jne .vt_fail
    pop ds
    pop es
    pop di
    pop bx
    pop ax
    clc
    ret
.vt_fail:
    pop ds
    pop es
    pop di
    pop bx
    pop ax
    stc
    ret

; ---- k_load: read [cnt_w] sectors at LBA [lba_w] to [buf_lin] ----
; EDD (AH=42h) if available, else CHS (AH=02h). 1 sector/call. CF=1 on fail.
k_load:
%ifdef PXE_EMBED
    ; PXE/NBP buildi (mkpxe.sh): kernel NBP icinde gomulu, hazir 0x40000'de
    clc
    ret
%else
    mov dl, [boot_drive]
    mov [chunk], dl
    ; ---- EDD probe ----
    xor ax, ax
    mov es, ax
    mov di, 0x5900
    mov dl, [chunk]
    mov ah, 0x41
    mov bx, 0x55AA
    int 0x13
    jc .kchs
    cmp bx, 0xAA55
    jne .kchs
    mov di, [lba_w]
    mov si, [cnt_w]
.kedd:
    test si, si
    jz .kdone
    mov byte [0x5900], 16
    mov byte [0x5901], 0
    mov word [0x5902], 1
    mov word [0x5904], 0
    mov word [0x5906], 0x0700
    mov eax, edi
    mov [0x5908], eax
    mov dword [0x590C], 0
    mov dl, [chunk]
    push si
    mov si, 0x5900
    mov ax, 0x4200
    int 0x13
    pop si
    jc .kfail
    push si
    push di
    mov eax, [buf_lin]
    mov ebx, eax
    shr eax, 4
    mov es, ax
    and ebx, byte 0x0F
    mov si, 0x7000
    mov di, bx
    mov cx, 256
    rep movsw
    pop di
    pop si
    add dword [buf_lin], 512
    inc di
    dec si
    jmp .kedd
.kchs:
    mov di, [lba_w]
    mov si, [cnt_w]
.kn:
    test si, si
    jz .kdone
    mov ax, di
    xor dx, dx
    div word [spt_w]
    inc dx
    mov cx, dx
    xor dx, dx
    div word [heads_w]
    mov dh, dl
    mov ch, al
    mov ax, 0x0700
    mov es, ax
    xor bx, bx
    mov dl, [chunk]
    mov ax, 0x0201
    int 0x13
    jc .kfail
    push si
    push di
    mov eax, [buf_lin]
    mov ebx, eax
    shr eax, 4
    mov es, ax
    and ebx, byte 0x0F
    mov si, 0x7000
    mov di, bx
    mov cx, 256
    rep movsw
    pop di
    pop si
    add dword [buf_lin], 512
    inc di
    dec si
    jmp .kn
.kfail:
    stc
    ret
.kdone:
    clc
    ret
%endif

    BITS 32
pmode_entry:
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov esp, 0x10000 - 16
    mov byte [0xB8024], 'm'
    mov byte [0xB8025], 0x0F
    mov byte [0xB8F08], '1'
    mov byte [0xB8F09], 0x0F

    cmp word [0x90000], 0x4B53
    jne .pio_fallback
    mov esi, 0x40000
    mov edi, 0x100000
    mov ecx, 512 * 128
    rep movsd
    jmp .kload_done
.pio_fallback:
    mov edi, 0x100000
    mov esi, 64
    mov edx, 512
    call ata_read_pm
    test eax, eax
    jnz disk_err_pm
.kload_done:
    mov byte [0xB8F0A], '2'
    mov byte [0xB8F0B], 0x0F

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

    push 0x18
    push lmode_entry
    retf

    BITS 64
lmode_entry:
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov rsp, 0x70000 - 16
    cld
%ifdef PXE_EMBED
    mov dword [0x90004], 0x5245
%else
    mov dword [0x90004], 0
%endif
    mov byte [0xB8F0C], '3'
    mov byte [0xB8F0D], 0x0F

    ; Verify HBO header at 0x100000
    mov rdi, 0x100000
    mov eax, [rdi]
    cmp eax, 0x014F4248
    je hbo_ok
    mov rsi, msg_bad
    call serial_puts
    jmp halt

hbo_ok:
    mov byte [0xB8F0E], '4'
    mov byte [0xB8F0F], 0x0F
    mov eax, [rdi + 16]        ; kernel_size
    mov ecx, [rdi + 20]        ; bss_size

    ; Copy kernel data from 0x100024 to 0x100000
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
    mov byte [0xB8F10], '5'
    mov byte [0xB8F11], 0x0F

    ; Zero BSS
    mov rdi, 0x100000
    add rdi, rax
    xor eax, eax
    rep stosb
    mov byte [0xB8F12], '6'
    mov byte [0xB8F13], 0x0F

    ; Build fake bit_table at 0x500000 for BIOS boot
    mov rdi, 0x500000
    xor eax, eax
    mov ecx, 64
    rep stosq

    mov qword [0x500000], 0x414C4948
    mov qword [0x500008], 1

    mov eax, [0x6300]
    mov [0x500010], eax
    mov dword [0x500014], 0
    mov eax, [0x6304]
    mov [0x500018], eax
    mov eax, [0x6308]
    mov [0x50001C], eax
    mov eax, [0x6310]
    mov [0x500020], eax
    movzx eax, word [0x630C]
    mov [0x500024], ax
    mov word [0x500026], 1

    ; ---- Convert E820 entries to internal 48B map at 0x510000 ----
    ; internal entry: type u32@0, base u64@8, pages u64@24
    ; E820 type 1 -> internal 7 (usable); others -> 6 (reserved)
    mov qword [0x500028], 0x510000
    mov qword [0x500038], 48
    mov ecx, [0x7FF0]
    xor r11, r11
    test ecx, ecx
    jz .fake_map
    mov rsi, 0x8000
    mov rdi, 0x510000
    xor r8, r8
.cvt:
    mov r9, [rsi]
    mov r10, [rsi+8]
    shr r10, 12
    test r10, r10
    jz .cvt_skip
    mov rax, 0x100000
    cmp r9, rax
    jb .cvt_skip
    mov rax, 0x100000000
    cmp r9, rax
    jae .cvt_skip
    mov rax, r9
    shr rax, 12
    add rax, r10
    cmp rax, r11
    jbe .cvt_t
    mov r11, rax
.cvt_t:
    mov eax, [rsi+16]
    mov edx, 6
    cmp eax, 1
    jne .cvt_store
    mov edx, 7
.cvt_store:
    mov [rdi], edx
    mov qword [rdi+4], 0
    mov [rdi+8], r9
    mov qword [rdi+16], 0
    mov [rdi+24], r10
    add rdi, 48
    inc r8
.cvt_skip:
    add rsi, 24
    dec ecx
    jnz .cvt
    test r8, r8
    jz .fake_map
    mov [0x500040], r8
    mov rax, r8
    imul rax, rax, 48
    mov [0x500030], rax
    jmp .map_done
.fake_map:
    mov qword [0x510000], 7
    mov qword [0x510008], 0x1000000
    mov qword [0x510018], 0x1F000
    mov qword [0x500030], 48
    mov qword [0x500040], 1
.map_done:
    ; ---- serial summary: MAPOK/MAPFK mm=<count> top=<pages, 6 hex> ----
    mov rsi, msg_mapok
    test r11, r11
    jnz .pr
    mov rsi, msg_mapfk
.pr:
    call serial_puts
    mov eax, [0x500040]
    call serial_hex8
    mov rsi, msg_maptop
    call serial_puts
    mov rax, r11
    call serial_hex24
    mov rsi, msg_nl
    call serial_puts

    mov byte [0xB8F14], '7'
    mov byte [0xB8F15], 0x0F
    ; FS base = 0 (PXE EBDA canary kirlenmesini onle)
    mov ecx, 0xC0000100
    xor eax, eax
    xor edx, edx
    wrmsr

    mov byte [0xB8F16], '8'
    mov byte [0xB8F17], 0x0F
    mov rdi, 0x500000
    mov rax, 0x100000
    jmp rax

    BITS 32
ata_read_pm:
    push edi
    push esi
    push edx
    push ebx
    push ebp

    mov ebx, esi
    mov ebp, edx

.next_sector:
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

serial_hex8:
    push rax
    push rbx
    mov bl, al
    shr al, 4
    call .nib
    mov al, bl
    call .nib
    pop rbx
    pop rax
    ret
.nib:
    and al, 0x0F
    cmp al, 10
    jb .nb
    add al, 0x07
.nb:
    add al, 0x30
    call serial_putc
    ret

serial_hex24:
    push rax
    shr rax, 16
    call serial_hex8
    pop rax
    push rax
    shr rax, 8
    call serial_hex8
    pop rax
    call serial_hex8
    ret

halt:
    cli
    hlt
    jmp halt

; Data
boot_drive db 0
chunk    db 0
buf_lin  dd 0
cnt_w    dw 0
lba_w    dw 0
spt_w    dw 0
heads_w  dw 0
k_lba_slot dw 64
msg_disk   db "DISK ERR", 0
msg_bad    db "BAD HBO", 0
msg_mapok  db "MAPOK mm=", 0
msg_mapfk  db "MAPFK mm=", 0
msg_maptop db " top=", 0
msg_nl     db 10, 0

; GDT
align 16
gdt:
    dq 0
    dq 0x00CF9A000000FFFF
    dq 0x00CF92000000FFFF
    dq 0x00209A0000000000
gdt_end:

gdt_ptr:
    dw gdt_end - gdt - 1
    dd gdt

; Pad to fill LBAs 1-63
    times 63*512 - ($ - $$) db 0
