    BITS 16
    ORG 0

%ifndef TEST
%define TEST 0
%endif
%define PAINT_STUB 1
%macro RST 0
    cli
    mov al, 0xFE
    out 0x64, al
    hlt
%endmacro

;==============================================================================
; pxestub.asm v2 - HilalOS PXE NBP head
; Dosya duzeni (mkpxe.sh ile sabit):
;   [0..1023]        : bu stub (1 KiB)
;   [1024..33279]    : stage2 (32256 B, PXE_EMBED ile derlenmis)
;   [33280..]        : kernel HBO (36 B baslik + govde)
;
; Giris kosullari (hepsi desteklenir):
;   - ROM: 0x7C00 tabanina yukleyip ofset 0'a atlar  -> EB 03 ile ofset 5'e
;   - iPXE pxe exec: dogrudan dosya ofseti 5'e atlar
;   - Taban 0x7C00 veya 0x10000 veya herhangi paragraf hizali adres:
;     taban runtime'da CS:IP'den hesaplanir (CS*16+IP - ofset).
; Is: stage2'yi 0x10000'e, kernel'i 0x40000'e kopyala, stage2'ye atla.
; Disk YOK: stage2 PXE_EMBED'de k_load no-op'tur (kernel hazir kabul edilir).
;==============================================================================

    jmp short start                     ; EB 03
    times 5 - ($ - $$) db 0x90          ; 90 90 90 (ofset 5 = kod basi)

start:
    cli
%ifdef PAINT_STUB
    push es
    mov ax, 0xB800
    mov es, ax
    mov word [es:0], 0x0F48
    mov word [es:2], 0x0F53
    mov word [es:4], 0x0F54
    mov word [es:6], 0x0F55
    mov word [es:8], 0x0F42
    mov word [es:10], 0x0F21
    pop es
%endif
    call here
here:
    pop bp                              ; bp = bu noktanin IP'si
    xor eax, eax
    mov ax, cs
    shl eax, 4
    movzx ebx, bp
    add eax, ebx                        ; eax = bu noktanin lineer adresi
    sub eax, (here - $$)                ; - dosya ofseti = yukleme tabani
    shr eax, 4                          ; eax = taban segmenti
    mov ds, ax
    xor ax, ax
    mov ss, ax
    mov sp, 0x7000
    cld
    ; --- diagnostic: S at row 23 col 0 ---
    push es
    mov ax, 0xB800
    mov es, ax
    mov word [es:23 * 160], 0x0F53
    pop es
    ; PXE rescue marker is set by stage2 (0x60004); not needed here.
%ifdef PAINT_STUB
    push es
    push eax
    push ebx
    push cx
    push dx
    mov bx, ds                          ; taban segmenti
    mov ax, 0xB800
    mov es, ax
    mov di, 24                          ; satir0 sutun12
    mov cx, 4
.hxl:
    rol bx, 4
    mov ax, bx
    and ax, 0x0F
    cmp al, 9
    jbe .hxd
    add al, 7
.hxd:
    add al, '0'
    mov ah, 0x0F
    mov [es:di], ax
    add di, 2
    loop .hxl
    pop dx
    pop cx
    pop ebx
    pop eax
    pop es
%endif
%if TEST = 1
    RST
%endif

    ; --- kernel: 0x40000'a geriye dogru, 64K sinirinda parcali ---
    ; Gercek modda segment limiti 64K'dir; 32-bit offset (a32) #GP verir.
    ; Bu yuzden her parca tek 64K segmentine sigacak sekilde bolunur
    ; ve 16-bit rep movsb ile kopyalanir.
    mov si, 33280
    mov eax, [si + 16]                  ; ds=taban: HBO kernel_size
    add eax, 36                         ; + HBO basligi
    mov [klen], eax
    mov bp, ds                          ; taban segmenti (korunur)
    movzx ebx, bp
    shl ebx, 4
    add ebx, 33280                      ; kaynak lineer taban
.kbnext:
    mov eax, [klen]
    test eax, eax
    jz .kdone
    ; --- kaynak son bayt: edx = ebx + klen - 1 ---
    mov edx, ebx
    add edx, eax
    dec edx
    cmp edx, 0x10FFEF
    ja .krange
    cmp edx, 0x100000
    jb .ks_al
    mov ecx, 0xFFFF                     ; 1MB ustu: son 64K segmenti
    mov eax, edx
    sub eax, 0xFFFF0
    jmp .ks_off
.ks_al:
    mov ecx, edx                        ; 64K hizali segment
    shr ecx, 16
    shl ecx, 12
    mov eax, edx
    and eax, 0xFFFF
.ks_off:
    mov [sseg], cx
    mov [soff], ax
    ; --- hedef son bayt: edi = 0x40000 + klen - 1 (< 1MB) ---
    mov eax, [klen]
    mov edi, 0x40000
    add edi, eax
    dec edi
    mov ecx, edi
    shr ecx, 16
    shl ecx, 12
    mov [dseg], cx
    mov ecx, edi
    and ecx, 0xFFFF
    mov [doff], cx
    ; --- parca = min(klen, soff+1, doff+1, 0x8000) ---
    mov eax, [klen]
    movzx ecx, word [soff]
    inc ecx
    cmp ecx, eax
    jbe .k1
    mov ecx, eax
.k1:
    movzx edx, word [doff]
    inc edx
    cmp edx, ecx
    jae .k2
    mov ecx, edx
.k2:
    cmp ecx, 0x8000
    jbe .k3
    mov ecx, 0x8000
.k3:
    mov [chunk], ecx
    mov es, [dseg]
    mov si, [soff]
    mov di, [doff]
    mov cx, [chunk]
    mov ds, [sseg]
    std
    rep movsb
    cld
    mov ds, bp
    mov eax, [klen]
    sub eax, [chunk]
    mov [klen], eax
    jmp .kbnext
.krange:
    mov ax, 0xB800
    mov es, ax
    mov word [es:23 * 160 + 2], 0x0F58  ; 'X': kaynak 1MB+64K ustu
    cli
    hlt
    jmp $
.kdone:
    push ax
    mov ax, 0xB800
    mov es, ax
    mov word [es:23 * 160 + 4], 0x0F6B  ; 'k': kernel kopya tamam
    pop ax
%if TEST = 2
    RST
%endif

    ; --- stage2: file+1024 -> 0x10000 (32256 B) ---
    mov ax, bp
    mov ds, ax
    mov ax, 0x1000
    mov es, ax
    mov si, 1024
    xor di, di
    mov cx, 32256 >> 1                  ; 16128 kelime
    rep movsw
    push ax
    mov ax, 0xB800
    mov es, ax
    mov word [es:23 * 160 + 6], 0x0F74  ; 't': stage2 kopya tamam
    mov word [es:23 * 160 + 8], 0x0F6A  ; 'j': stage2'ye atliyor
    pop ax

%if TEST = 3
    RST
%endif
    ; --- stage2'ye atla (boot drive yok: int13 hatalari zararsiz) ---
    mov dl, 0x80
    jmp 0x1000:0x0000

    ; --- kopya degiskenleri ---
    klen  dd 0
    sseg  dw 0
    soff  dw 0
    dseg  dw 0
    doff  dw 0
    chunk dd 0

    times 1024 - ($ - $$) db 0
