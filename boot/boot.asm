;==============================================================================
; HilalOS UEFI Bootloader v1 - Phase 1
;
; Flat binary output, wrapped as PE32+ by mkpe32.
; UEFI calling convention: Microsoft x64 (RCX, RDX, R8, R9)
;==============================================================================
    BITS 64
    ORG 0
    default rel

;==============================================================================
; UEFI Entry Point
; EfiMain(IN EFI_HANDLE ImageHandle, IN EFI_SYSTEM_TABLE *SystemTable)
; RCX = ImageHandle, RDX = SystemTable
;==============================================================================
entry:
    mov [image_handle], rcx
    mov [system_table], rdx

    ; SystemTable->ConOut (offset 0x40 in EFI_SYSTEM_TABLE)
    mov rax, [rdx + 0x40]
    mov [conout], rax

    ; ClearScreen(ConOut) - offset 0x38 in protocol
    mov rcx, rax
    sub rsp, 0x20
    call [rcx + 0x38]
    add rsp, 0x20

    ; OutputString(ConOut, banner) - offset 0x10
    mov rcx, [conout]
    lea rdx, [str_banner]
    sub rsp, 0x20
    call [rcx + 0x10]
    add rsp, 0x20

    ; Init framebuffer
    call init_framebuffer

    ; OutputString(ConOut, cpu_msg)
    mov rcx, [conout]
    lea rdx, [str_cpu]
    sub rsp, 0x20
    call [rcx + 0x10]
    add rsp, 0x20

    ; Detect CPU vendor
    mov rax, 0
    cpuid
    lea rdi, [cpu_vendor]
    mov [rdi], ebx
    mov [rdi + 4], edx
    mov [rdi + 8], ecx

    ; OutputString(ConOut, cpu_vendor)
    mov rcx, [conout]
    lea rdx, [cpu_vendor]
    sub rsp, 0x20
    call [rcx + 0x10]
    add rsp, 0x20

    ; OutputString(ConOut, newline)
    mov rcx, [conout]
    lea rdx, [str_newline]
    sub rsp, 0x20
    call [rcx + 0x10]
    add rsp, 0x20

    ; OutputString(ConOut, kernel_msg)
    mov rcx, [conout]
    lea rdx, [str_kernel]
    sub rsp, 0x20
    call [rcx + 0x10]
    add rsp, 0x20

    ; Build BIT
    call build_bit

    ; OutputString(ConOut, boot_ok)
    mov rcx, [conout]
    lea rdx, [str_boot_ok]
    sub rsp, 0x20
    call [rcx + 0x10]
    add rsp, 0x20

    ; Exit boot services
    call exit_boot_services

    ; Jump to kernel
    mov rdi, BIT_ADDR
    mov rax, [rdi + 24]            ; BIT->entry_point
    jmp rax

;==============================================================================
; Halt
;==============================================================================
halt:
    cli
    hlt
    jmp halt

;==============================================================================
; Initialize GOP (Graphics Output Protocol)
;==============================================================================
init_framebuffer:
    push rbp
    mov rbp, rsp
    sub rsp, 0x30

    lea rcx, [gop_guid]
    xor rdx, rdx
    lea r8, [gop_ptr]
    mov rax, [system_table]
    mov rax, [rax + 0x60]          ; BootServices
    call [rax + 0x70]              ; LocateProtocol

    test rax, rax
    jnz .no_gop

    mov rax, [gop_ptr]
    mov rax, [rax + 0x08]          ; GOP->Mode
    mov [gop_mode], rax

    mov rcx, [rax + 0x08]          ; Mode->Info
    mov [gop_info], rcx

    mov rax, [gop_ptr]
    mov rax, [rax]                 ; GOP->Mode->FrameBufferBase
    mov [framebuffer_base], rax

    mov rax, [gop_info]
    mov r8d, [rax + 0x10]          ; HorizontalResolution
    mov [screen_width], r8d
    mov r8d, [rax + 0x14]          ; VerticalResolution
    mov [screen_height], r8d
    mov r8d, [rax + 0x18]          ; PixelsPerScanLine
    mov [screen_pitch], r8d

    mov rcx, [conout]
    lea rdx, [str_gop_ok]
    sub rsp, 0x20
    call [rcx + 0x10]
    add rsp, 0x20

    leave
    ret

.no_gop:
    mov rcx, [conout]
    lea rdx, [str_gop_fail]
    sub rsp, 0x20
    call [rcx + 0x10]
    add rsp, 0x20

    leave
    ret

;==============================================================================
; Build BIT (Boot Information Table) at physical address 0x80000
;==============================================================================
build_bit:
    push rbp
    mov rbp, rsp

    mov rdi, BIT_ADDR

    mov dword [rdi], 0x414C4948       ; Magic "HILA"
    mov dword [rdi + 4], 192          ; Total size
    mov dword [rdi + 8], 1            ; Version
    mov dword [rdi + 12], 0           ; Flags

    mov qword [rdi + 16], 0x100000    ; Kernel base
    mov qword [rdi + 24], 0x100000    ; Entry point
    mov qword [rdi + 32], 0           ; Kernel size

    mov rax, [framebuffer_base]
    mov qword [rdi + 40], rax         ; Framebuffer addr
    mov eax, [screen_width]
    mov dword [rdi + 48], eax
    mov eax, [screen_height]
    mov dword [rdi + 52], eax
    mov eax, [screen_pitch]
    mov dword [rdi + 56], eax
    mov word [rdi + 60], 32
    mov word [rdi + 62], 1

    mov qword [rdi + 64], 0           ; RSDP
    mov qword [rdi + 72], 0           ; MMAP addr
    mov dword [rdi + 80], 0
    mov dword [rdi + 84], 0

    mov rax, [system_table]
    mov qword [rdi + 88], rax         ; UEFI Systab
    mov rax, [system_table]
    mov rax, [rax + 0x68]
    mov qword [rdi + 96], rax         ; UEFI Runtime

    mov qword [rdi + 104], 0          ; Boot time
    mov qword [rdi + 112], 0          ; Cmdline
    mov dword [rdi + 120], 0
    mov dword [rdi + 124], 0
    mov qword [rdi + 128], 0

    lea rax, [cpu_vendor]
    mov qword [rdi + 136], rax        ; CPU vendor
    mov dword [rdi + 144], 0
    mov dword [rdi + 148], 0

    leave
    ret

;==============================================================================
; Exit Boot Services
;==============================================================================
exit_boot_services:
    push rbp
    mov rbp, rsp
    sub rsp, 0x50

    mov r15, [system_table]
    mov r15, [r15 + 0x60]            ; BootServices

    ; GetMemoryMap(NULL, &size, NULL, &key, &desc_size, &desc_ver)
    xor rcx, rcx
    lea rdx, [memmap_size]
    xor r8, r8
    lea r9, [memmap_key]
    lea rax, [memmap_desc_size]
    mov [rsp + 0x20], rax
    lea rax, [memmap_desc_ver]
    mov [rsp + 0x28], rax
    call [r15 + 0x48]

    ; AllocatePool(MapSize, &buffer)
    mov ecx, [memmap_size]
    add ecx, 0x20
    xor rdx, rdx
    lea r8, [memmap_buffer]
    mov r15, [system_table]
    mov r15, [r15 + 0x60]
    call [r15 + 0x28]

    ; GetMemoryMap with buffer
    lea rcx, [memmap_size]
    mov rdx, [memmap_buffer]
    lea r8, [memmap_key]
    lea r9, [memmap_desc_size]
    lea rax, [memmap_desc_ver]
    mov [rsp + 0x20], rax
    mov r15, [system_table]
    mov r15, [r15 + 0x60]
    call [r15 + 0x48]

    test rax, rax
    jnz .fail

    ; ExitBootServices
    mov rcx, [image_handle]
    mov rdx, [memmap_key]
    mov r15, [system_table]
    mov r15, [r15 + 0x60]
    call [r15 + 0x60]

    test rax, rax
    jnz .fail

    leave
    ret

.fail:
    mov rcx, [conout]
    lea rdx, [str_exit_fail]
    sub rsp, 0x20
    call [rcx + 0x10]
    add rsp, 0x20
    jmp halt

;==============================================================================
; Data
;==============================================================================
align 8

image_handle:       dq 0
system_table:       dq 0
conout:             dq 0
gop_ptr:            dq 0
gop_mode:           dq 0
gop_info:           dq 0
framebuffer_base:   dq 0
screen_width:       dd 0
screen_height:      dd 0
screen_pitch:       dd 0
memmap_size:        dd 0
memmap_key:         dq 0
memmap_desc_size:   dd 0
memmap_desc_ver:    dd 0
memmap_buffer:      dq 0

cpu_vendor:         times 16 db 0

gop_guid:
    dd 0x9042A9DE
    dw 0x23DC
    dw 0x4A38
    db 0x96, 0xFB, 0x7A, 0xDE, 0xD0, 0x80, 0x86, 0xA0

str_banner:   dw 'H','i','l','a','l','O','S',' ','B','o','o','t',' ','v','0','.','1',13,10,0
str_cpu:      dw 'C','P','U',' ','.','.','.','.','.','.','.','.','.','.',' ',' ',0
str_gop_ok:   dw 'F','B',' ','.','.','.','.','.','.','.','.','.','.',' ','O','K',13,10,0
str_gop_fail: dw 'F','B',' ','.','.','.','.','.','.','.','.','.','.',' ','F','A','I','L',13,10,0
str_kernel:   dw 'K','e','r','n','e','l',' ','.','.','.','.','.','.',' ','s','t','a','g','e',13,10,0
str_boot_ok:  dw 'B','o','o','t',' ','.','.','.','.','.','.','.','.','.','O','K',13,10,0
str_exit_fail:dw 'E','x','i','t',' ','B','o','o','t',' ','F','a','i','l','e','d','!',13,10,0
str_newline:  dw 13,10,0

BIT_ADDR equ 0x00080000
