; Minimal 64-bit test program
; Just returns (infinite hlt loop) after writing a character
BITS 64

section .text
global _start
_start:
    mov dx, 0x3FD
.wait:
    in al, dx
    and al, 0x20
    jz .wait
    mov al, 'E'
    mov dx, 0x3F8
    out dx, al

    mov dx, 0x3FD
.wait2:
    in al, dx
    and al, 0x20
    jz .wait2
    mov al, 0x0A
    mov dx, 0x3F8
    out dx, al

.loop:
    hlt
    jmp .loop
