    BITS 16
    ORG 0x7C00

start:
    cli
    xor ax, ax
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov sp, 0x7C00
    sti
    mov [boot_drive], dl

    ; Load stage2 from LBA 1-32 to 0x10000 via ATA PIO
    mov ax, 0x1000
    mov es, ax
    xor bx, bx

    mov cx, 32
    mov word [lba_lo], 1

.load_loop:
    push cx
    call ata_read_one
    jc disk_err

    add bx, 512
    jnc .no_carry
    mov ax, es
    add ax, 0x1000
    mov es, ax
.no_carry:

    inc word [lba_lo]
    jnc .no_carry2
    inc word [lba_hi]
.no_carry2:

    pop cx
    loop .load_loop

    jmp 0x1000:0x0000

ata_read_one:
    mov dx, 0x1F7
.wait_bsy:
    in al, dx
    test al, 0x80
    jnz .wait_bsy

    mov dx, 0x1F6
    mov al, 0xE0
    mov ah, byte [lba_hi]
    and ah, 0x0F
    or al, ah
    out dx, al

    mov dx, 0x1F2
    mov al, 1
    out dx, al

    mov dx, 0x1F3
    mov al, byte [lba_lo]
    out dx, al

    mov dx, 0x1F4
    mov al, byte [lba_lo + 1]
    out dx, al

    mov dx, 0x1F5
    mov al, byte [lba_lo + 2]
    out dx, al

    mov dx, 0x1F7
    mov al, 0x20
    out dx, al

.wait_drq:
    mov dx, 0x1F7
    in al, dx
    test al, 0x80
    jnz .wait_drq
    test al, 0x01
    jnz .err
    test al, 0x08
    jz .wait_drq

    mov dx, 0x1F0
    mov di, bx
    mov cx, 256
    rep insw
    clc
    ret

.err:
    stc
    ret

disk_err:
    mov si, msg
    call print
    xor ax, ax
    int 0x16
    int 0x19

print:
    lodsb
    or al, al
    jz .d
    mov ah, 0x0E
    int 0x10
    jmp print
.d: ret

msg db "Boot error", 0
boot_drive db 0
lba_lo dw 1
lba_hi dw 0

    times 446 - ($ - $$) db 0
    db 0x80
    db 0x00, 0x02, 0x00
    db 0x0C
    db 0xFF, 0xFF, 0xFF
    dd 256
    dd 131072 - 256

    times 512 - 2 - ($ - $$) db 0
    dw 0xAA55
