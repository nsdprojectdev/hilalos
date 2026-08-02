;
; HilalOS UEFI Bootloader - Phase 1
; NASM win64 object format, linked with mingw-w64 ld
;
BITS 64
default rel

section .text
global EfiMain
extern LoadKernelFromDisk

EfiMain:
    push rbp
    mov rbp, rsp
    sub rsp, 0x30

    mov [image_handle], rcx
    mov [system_table], rdx

    mov rax, [rdx + 0x40]
    mov [conout], rax

    mov rcx, rax
    call [rcx + 0x30]

    mov rcx, [conout]
    lea rdx, [str_banner]
    call [rcx + 0x08]

    lea rdi, [cpu_vendor]
    mov rax, 0
    cpuid
    mov [rdi], ebx
    mov [rdi + 4], edx
    mov [rdi + 8], ecx
    mov byte [rdi + 12], 0

    ; Convert ASCII vendor to UTF-16 (CHAR16)
    lea rsi, [cpu_vendor]
    lea rdi, [cpu_vendor_utf16]
    xor rcx, rcx
.conv_loop:
    mov al, [rsi + rcx]
    test al, al
    jz .conv_done
    mov [rdi + rcx*2], ax       ; store byte zero-extended to word
    inc rcx
    cmp rcx, 12
    jb .conv_loop
.conv_done:
    mov word [rdi + rcx*2], 0   ; null terminator

    mov rcx, [conout]
    lea rdx, [str_cpu]
    call [rcx + 0x08]

    mov rcx, [conout]
    lea rdx, [cpu_vendor_utf16]
    call [rcx + 0x08]

    mov rcx, [conout]
    lea rdx, [str_newline]
    call [rcx + 0x08]

    mov rcx, [conout]
    lea rdx, [str_kernel]
    call [rcx + 0x08]

    ; LoadKernelFromDisk(ImageHandle, SystemTable)
    mov rcx, [image_handle]
    mov rdx, [system_table]
    call LoadKernelFromDisk
    test rax, rax
    jnz .kernel_fail

    ; Locate GOP protocol
    lea rcx, [gop_guid]
    xor rdx, rdx
    lea r8, [gop_ptr]
    mov rax, [system_table]
    mov rax, [rax + 0x60]
    call [rax + 0x140]

    test rax, rax
    jnz .no_gop

    mov rax, [gop_ptr]
    mov rax, [rax + 24]         ; GOP->Mode
    mov [gop_mode], rax

    mov rax, [rax + 24]          ; Mode->FrameBufferBase
    mov [framebuffer_base], rax
    mov r11, BIT_ADDR
    mov qword [r11 + 0x10], rax  ; BIT->fb.addr

    mov rax, [gop_mode]
    mov rax, [rax + 8]           ; Mode->Info
    mov [gop_info], rax

    mov r8d, [rax + 4]           ; Info->HorizontalResolution
    mov [screen_width], r8d
    mov dword [r11 + 0x18], r8d  ; BIT->fb.width
    mov r8d, [rax + 8]           ; Info->VerticalResolution
    mov [screen_height], r8d
    mov dword [r11 + 0x1C], r8d  ; BIT->fb.height
    mov r8d, [rax + 16]          ; Info->PixelsPerScanLine
    mov [screen_pitch], r8d
    mov dword [r11 + 0x20], r8d  ; BIT->fb.pitch
    mov word [r11 + 0x24], 32    ; BIT->fb.bpp
    mov word [r11 + 0x26], 1     ; BIT->fb.format

    mov rcx, [conout]
    lea rdx, [str_gop_ok]
    call [rcx + 0x08]

.after_gop:
    ; === Save BootServices pointer ===
    mov rax, [system_table]
    mov r15, [rax + 0x60]

    ; === Allocate buffer for memory map at a fixed address ===
    mov rax, 0x1000000           ; 16MB — safe area
    mov [memmap_buffer], rax
    mov qword [memmap_size], 1048576  ; 1MB buffer

    ; === Loop: GetMemoryMap → Store → ExitBootServices → retry if needed ===
.ebs_loop:
    lea rcx, [memmap_size]
    mov rdx, [memmap_buffer]
    lea r8, [memmap_key]
    lea r9, [memmap_desc_size]
    lea rax, [memmap_desc_ver]
    mov [rsp + 0x20], rax
    call [r15 + 0x38]            ; GetMemoryMap
    test rax, rax
    jz .mmap_ok

.mmap_ok:
    ; Store memory map info in BIT
    mov r11, BIT_ADDR
    mov rax, [memmap_buffer]
    mov [r11 + 0x28], rax        ; BIT->mmap.addr
    mov rax, [memmap_size]
    mov [r11 + 0x30], rax        ; BIT->mmap.size
    mov rax, [memmap_desc_size]
    mov [r11 + 0x38], rax        ; BIT->mmap.entry_size
    xor rdx, rdx
    mov rax, [memmap_size]
    div qword [memmap_desc_size]
    mov [r11 + 0x40], rax        ; BIT->mmap.entry_count

    ; Try ExitBootServices
    mov rcx, [image_handle]
    mov rdx, [memmap_key]
    call [r15 + 0xE8]
    test rax, rax
    jz .ebs_done

    ; EBS failed — re-query and retry
    jmp .ebs_loop

.ebs_done:
    ; === Jump to kernel ===
    ; System V ABI: RSP must be 8 mod 16 at function entry
    and rsp, ~0xF
    sub rsp, 8
    mov rdi, BIT_ADDR
    mov rax, 0x100000
    jmp rax

.no_gop:
    mov rcx, [conout]
    lea rdx, [str_gop_fail]
    call [rcx + 0x08]
    jmp .after_gop

.mmap_fail:
    mov rcx, [conout]
    lea rdx, [str_mmap_fail]
    call [rcx + 0x08]
    jmp halt

.kernel_fail:
    mov rcx, [conout]
    lea rdx, [str_kernel_fail]
    call [rcx + 0x08]
    jmp halt

.exit_fail:
    mov rcx, [conout]
    lea rdx, [str_exit_fail]
    call [rcx + 0x08]
    jmp halt

halt:
    cli
    hlt
    jmp halt

section .data
align 8

image_handle:     dq 0
system_table:     dq 0
conout:           dq 0
gop_ptr:          dq 0
gop_mode:         dq 0
gop_info:         dq 0
framebuffer_base: dq 0
screen_width:     dd 0
screen_height:    dd 0
screen_pitch:     dd 0
memmap_size:      dq 0
memmap_key:       dq 0
memmap_desc_size: dq 0
memmap_desc_ver:  dd 0
memmap_buffer:    dq 0
cpu_vendor:       times 16 db 0
cpu_vendor_utf16: times 26 db 0

gop_guid:
    dd 0x9042A9DE
    dw 0x23DC
    dw 0x4A38
    db 0x96, 0xFB, 0x7A, 0xDE, 0xD0, 0x80, 0x51, 0x6A

section .rdata
align 2
str_banner:   dw 'H','i','l','a','l','O','S',' ','B','o','o','t',' ','v','0','.','1',13,10,0
str_cpu:      dw 'C','P','U',' ','.','.','.','.','.','.','.','.','.','.',' ',' ',0
str_gop_ok:   dw 'F','B',' ','.','.','.','.','.','.','.','.','.','.',' ','O','K',13,10,0
str_gop_fail: dw 'F','B',' ','.','.','.','.','.','.','.','.','.','.',' ','F','A','I','L',13,10,0
str_kernel:   dw 'K','e','r','n','e','l',' ','.','.','.','.','.','.',' ','l','o','a','d',13,10,0
str_kernel_fail:dw 'K','e','r','n','e','l',' ','f','a','i','l','e','d','!',13,10,0
str_mmap_fail: dw 'M','e','m','o','r','y',' ','M','a','p',' ','F','a','i','l','e','d','!',13,10,0
str_boot_ok:  dw 'B','o','o','t',' ','.','.','.','.','.','.','.','.','.','O','K',13,10,0
str_exit_fail:dw 'E','x','i','t',' ','B','o','o','t',' ','F','a','i','l','e','d','!',13,10,0
str_newline:  dw 13,10,0

BIT_ADDR equ 0x00080000
