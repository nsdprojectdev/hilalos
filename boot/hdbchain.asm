;==============================================================================
; hdbchain.asm - PXE NBP: chainload the local HDD MBR immediately.
;
; Purpose: keep DHCP/TFTP available for fast post-reset boots without letting
; the BIOS sit in its PXE timeout.  The NBP is loaded by the PXE ROM, copies
; itself to 0x0600 (so the MBR can safely overwrite 0x7C00), reads LBA 0 of
; BIOS drive 0x80 and jumps to it with DL=0x80.
;
; Build: nasm -f bin -o build/hdbchain.bin boot/hdbchain.asm
;==============================================================================
    BITS 16
    ORG 0

%define IMAGE_SIZE 512
%define ENTRY_OFF  5
%define RELOC_SEG  0x0060

start:
    jmp short entry
    times ENTRY_OFF - ($ - $$) db 0x90

entry:
    ; Already running from the relocated copy?
    mov ax, cs
    cmp ax, RELOC_SEG
    je relocated

    ; linear load base = CS*16 + IP_at_entry - ENTRY_OFF
    mov ax, cs
    mov ds, ax
    call get_ip
get_ip:
    pop si
    sub si, (get_ip - $$)
    sub si, ENTRY_OFF
    movzx eax, ax
    shl eax, 4
    movzx ebx, si
    add eax, ebx

    ; copy the image to 0x0600
    mov ebx, eax
    and ebx, 0x0F
    shr eax, 4
    mov ds, ax
    mov si, bx
    mov ax, RELOC_SEG
    mov es, ax
    xor di, di
    mov cx, IMAGE_SIZE
    cld
    rep movsb
    jmp RELOC_SEG:0x0000

relocated:
    cli
    xor ax, ax
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov sp, 0x7C00
    sti

    ; "HDD" marker on VGA text
    mov ax, 0xB800
    mov es, ax
    mov word [es:0], 0x0F48
    mov word [es:2], 0x0F44
    mov word [es:4], 0x0F44

    ; EDD DAP at 0x0500: read LBA 0 -> 0x0000:0x7C00
    xor ax, ax
    mov ds, ax
    mov word [0x0500], 16
    mov word [0x0502], 1
    mov word [0x0504], 0x7C00
    mov word [0x0506], 0
    mov dword [0x0508], 0
    mov dword [0x050C], 0

    mov bp, 3
.try_edd:
    mov si, 0x0500
    mov dl, 0x80
    mov ah, 0x42
    int 0x13
    jnc .read_ok
    xor ax, ax
    mov dl, 0x80
    int 0x13
    dec bp
    jnz .try_edd

    ; CHS fallback: cylinder 0, head 0, sector 1
    mov bp, 3
.try_chs:
    xor ax, ax
    mov es, ax
    mov bx, 0x7C00
    mov dl, 0x80
    xor dh, dh
    xor ch, ch
    mov cl, 1
    mov al, 1
    mov ah, 0x02
    int 0x13
    jnc .read_ok
    xor ax, ax
    mov dl, 0x80
    int 0x13
    dec bp
    jnz .try_chs
    jmp .fail

.read_ok:
    cmp word [0x7DFE], 0xAA55
    jne .fail
    mov dl, 0x80
    jmp 0x0000:0x7C00

.fail:
    mov ax, 0xB800
    mov es, ax
    mov word [es:0], 0x0F46
    int 0x18
.hang:
    cli
    hlt
    jmp .hang

    times 510 - ($ - $$) db 0
    dw 0xAA55
