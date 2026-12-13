    BITS 16
    ORG 0x7C00

; HilalOS Legacy BIOS Stage 1 (MBR) - v3 (size-slim)
; EDD (AH=42h) with CHS fallback. USB-HDD safe. No prompt: straight through.
start:
    cli
    xor ax, ax
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov sp, 0x7C00
    sti
    mov [bootdrv], dl

    ; A20
    mov ax, 0x2401
    int 0x15
    in al, 0x92
    or al, 2
    out 0x92, al

    ; geometry (CHS fallback data)
    mov dl, [bootdrv]
    mov ah, 0x08
    int 0x13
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

    ; Load stage2: LBA 1, 63 sectors -> 0x10000
    mov dl, [bootdrv]
    mov word [lba_w], 1
    mov word [cnt_w], 63
    mov dword [buf_lin], 0x10000
    call load_all
    jc disk_err

    jmp 0x1000:0x0000

; ---- load_all: read [cnt_w] sectors at LBA [lba_w] to [buf_lin] ----
; EDD (AH=42h) if available, else CHS (AH=02h). 1 sector/call. CF=1 on fail.
load_all:
    mov [chunk], dl
    mov di, [lba_w]
    mov si, [cnt_w]
    ; EDD probe
    xor ax, ax
    mov es, ax
    mov di, 0x5900
    mov dl, [chunk]
    mov ah, 0x41
    mov bx, 0x55AA
    int 0x13
    jc .chs
    cmp bx, 0xAA55
    jne .chs
    mov di, [lba_w]
    mov si, [cnt_w]
.edd:
    test si, si
    jz .done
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
    jc .fail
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
    jmp .edd
.chs:
    mov di, [lba_w]
    mov si, [cnt_w]
.next:
    test si, si
    jz .done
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
    jc .fail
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
    jmp .next
.fail:
    stc
    jmp .out
.done:
    clc
.out:
    ret

disk_err:
    push ax
    mov al, 'E'
    mov ah, 0x0E
    int 0x10
    pop ax
    mov al, ah
    call puthex
    mov ax, [lba_w]
    xchg al, ah
    call puthex
    mov ax, [lba_w]
    call puthex
reboot_key:
    xor ax, ax
    int 0x16
    int 0x19

puthex:
    push ax
    shr al, 4
    call .d
    pop ax
    and al, 0x0F
.d: cmp al, 10
    jb .o
    add al, 7
.o: add al, '0'
    mov ah, 0x0E
    int 0x10
    ret

bootdrv  db 0
chunk    db 0
buf_lin  dd 0

cnt_w    dw 0
lba_w    dw 0
spt_w    dw 0
heads_w  dw 0

    times 446 - ($ - $$) db 0
    db 0x80
    db 0x00, 0x02, 0x00
    db 0x0C
    db 0xFF, 0xFF, 0xFF
    dd 640
    dd 131072 - 640

    times 512 - 2 - ($ - $$) db 0
    dw 0xAA55
