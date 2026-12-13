00000000  FA                cli
00000001  31C0              xor ax,ax
00000003  8ED8              mov ds,ax
00000005  8EC0              mov es,ax
00000007  8ED0              mov ss,ax
00000009  BC007C            mov sp,0x7c00
0000000C  FB                sti
0000000D  88167B7D          mov [0x7d7b],dl
00000011  B80124            mov ax,0x2401
00000014  CD15              int 0x15
00000016  E492              in al,0x92
00000018  0C02              or al,0x2
0000001A  E692              out 0x92,al
0000001C  B408              mov ah,0x8
0000001E  CD13              int 0x13
00000020  31C0              xor ax,ax
00000022  88C8              mov al,cl
00000024  243F              and al,0x3f
00000026  A3857D            mov [0x7d85],ax
00000029  88F0              mov al,dh
0000002B  40                inc ax
0000002C  A3877D            mov [0x7d87],ax
0000002F  BE727D            mov si,0x7d72
00000032  E83101            call 0x166
00000035  B90900            mov cx,0x9
00000038  51                push cx
00000039  E83700            call 0x73
0000003C  59                pop cx
0000003D  7251              jc 0x90
0000003F  88C8              mov al,cl
00000041  0430              add al,0x30
00000043  B40E              mov ah,0xe
00000045  CD10              int 0x10
00000047  E2EF              loop 0x38
00000049  E82700            call 0x73
0000004C  7242              jc 0x90
0000004E  8A167B7D          mov dl,[0x7d7b]
00000052  C706837D0100      mov word [0x7d83],0x1
00000058  C706817D3F00      mov word [0x7d81],0x3f
0000005E  66C7067D7D000001  mov dword [0x7d7d],0x10000
         -00
00000067  E85000            call 0xba
0000006A  0F82C000          jc near 0x12e
0000006E  EA00000010        jmp 0x1000:0x0
00000073  B400              mov ah,0x0
00000075  CD1A              int 0x1a
00000077  89D3              mov bx,dx
00000079  83C312            add bx,byte +0x12
0000007C  B401              mov ah,0x1
0000007E  CD16              int 0x16
00000080  750C              jnz 0x8e
00000082  B400              mov ah,0x0
00000084  CD1A              int 0x1a
00000086  89D0              mov ax,dx
00000088  29D8              sub ax,bx
0000008A  78F0              js 0x7c
0000008C  F8                clc
0000008D  C3                ret
0000008E  F9                stc
0000008F  C3                ret
00000090  8A167B7D          mov dl,[0x7d7b]
00000094  80F201            xor dl,0x1
00000097  31C0              xor ax,ax
00000099  8EC0              mov es,ax
0000009B  BB007C            mov bx,0x7c00
0000009E  B90100            mov cx,0x1
000000A1  30F6              xor dh,dh
000000A3  B80102            mov ax,0x201
000000A6  CD13              int 0x13
000000A8  720D              jc 0xb7
000000AA  813EFE7D55AA      cmp word [0x7dfe],0xaa55
000000B0  7505              jnz 0xb7
000000B2  EA007C0000        jmp 0x0:0x7c00
000000B7  E98F00            jmp 0x149
000000BA  88167C7D          mov [0x7d7c],dl
000000BE  8B3E837D          mov di,[0x7d83]
000000C2  8B36817D          mov si,[0x7d81]
000000C6  85F6              test si,si
000000C8  7462              jz 0x12c
000000CA  89F8              mov ax,di
000000CC  31D2              xor dx,dx
000000CE  F736857D          div word [0x7d85]
000000D2  42                inc dx
000000D3  89D1              mov cx,dx
000000D5  31D2              xor dx,dx
000000D7  F736877D          div word [0x7d87]
000000DB  88D6              mov dh,dl
000000DD  88C5              mov ch,al
000000DF  B80007            mov ax,0x700
000000E2  8EC0              mov es,ax
000000E4  31DB              xor bx,bx
000000E6  8A167C7D          mov dl,[0x7d7c]
000000EA  B80102            mov ax,0x201
000000ED  CD13              int 0x13
000000EF  722C              jc 0x11d
000000F1  56                push si
000000F2  57                push di
000000F3  66A17D7D          mov eax,[0x7d7d]
000000F7  6689C3            mov ebx,eax
000000FA  66C1E804          shr eax,byte 0x4
000000FE  8EC0              mov es,ax
00000100  6683E30F          and ebx,byte +0xf
00000104  BE0070            mov si,0x7000
00000107  89DF              mov di,bx
00000109  B90001            mov cx,0x100
0000010C  F3A5              rep movsw
0000010E  5F                pop di
0000010F  5E                pop si
00000110  6681067D7D000200  add dword [0x7d7d],0x200
         -00
00000119  47                inc di
0000011A  4E                dec si
0000011B  EBA9              jmp short 0xc6
0000011D  893E837D          mov [0x7d83],di
00000121  890E857D          mov [0x7d85],cx
00000125  8916877D          mov [0x7d87],dx
00000129  F9                stc
0000012A  EB01              jmp short 0x12d
0000012C  F8                clc
0000012D  C3                ret
0000012E  50                push ax
0000012F  B045              mov al,0x45
00000131  B40E              mov ah,0xe
00000133  CD10              int 0x10
00000135  58                pop ax
00000136  88E0              mov al,ah
00000138  E81400            call 0x14f
0000013B  A1837D            mov ax,[0x7d83]
0000013E  86C4              xchg al,ah
00000140  E80C00            call 0x14f
00000143  A1837D            mov ax,[0x7d83]
00000146  E80600            call 0x14f
00000149  31C0              xor ax,ax
0000014B  CD16              int 0x16
0000014D  CD19              int 0x19
0000014F  50                push ax
00000150  C0E804            shr al,byte 0x4
00000153  E80300            call 0x159
00000156  58                pop ax
00000157  240F              and al,0xf
00000159  3C0A              cmp al,0xa
0000015B  7202              jc 0x15f
0000015D  0407              add al,0x7
0000015F  0430              add al,0x30
00000161  B40E              mov ah,0xe
00000163  CD10              int 0x10
00000165  C3                ret
00000166  AC                lodsb
00000167  08C0              or al,al
00000169  7406              jz 0x171
0000016B  B40E              mov ah,0xe
0000016D  CD10              int 0x10
0000016F  EBF5              jmp short 0x166
00000171  C3                ret
00000172  55                push bp
00000173  53                push bx
00000174  42                inc dx
00000175  3A5B31            cmp bl,[bp+di+0x31]
00000178  305D00            xor [di+0x0],bl
0000017B  0000              add [bx+si],al
0000017D  0000              add [bx+si],al
0000017F  0000              add [bx+si],al
00000181  0000              add [bx+si],al
00000183  0000              add [bx+si],al
00000185  0000              add [bx+si],al
00000187  0000              add [bx+si],al
00000189  0000              add [bx+si],al
0000018B  0000              add [bx+si],al
0000018D  0000              add [bx+si],al
0000018F  0000              add [bx+si],al
00000191  0000              add [bx+si],al
00000193  0000              add [bx+si],al
00000195  0000              add [bx+si],al
00000197  0000              add [bx+si],al
00000199  0000              add [bx+si],al
0000019B  0000              add [bx+si],al
0000019D  0000              add [bx+si],al
0000019F  0000              add [bx+si],al
000001A1  0000              add [bx+si],al
000001A3  0000              add [bx+si],al
000001A5  0000              add [bx+si],al
000001A7  0000              add [bx+si],al
000001A9  0000              add [bx+si],al
000001AB  0000              add [bx+si],al
000001AD  0000              add [bx+si],al
000001AF  0000              add [bx+si],al
000001B1  0000              add [bx+si],al
000001B3  0000              add [bx+si],al
000001B5  0000              add [bx+si],al
000001B7  0000              add [bx+si],al
000001B9  0000              add [bx+si],al
000001BB  0000              add [bx+si],al
000001BD  00800101          add [bx+si+0x101],al
000001C1  000C              add [si],cl
000001C3  FF                db 0xff
000001C4  FF                db 0xff
000001C5  FF800200          inc word [bx+si+0x2]
000001C9  0080FD01          add [bx+si+0x1fd],al
000001CD  0000              add [bx+si],al
000001CF  0000              add [bx+si],al
000001D1  0000              add [bx+si],al
000001D3  0000              add [bx+si],al
000001D5  0000              add [bx+si],al
000001D7  0000              add [bx+si],al
000001D9  0000              add [bx+si],al
000001DB  0000              add [bx+si],al
000001DD  0000              add [bx+si],al
000001DF  0000              add [bx+si],al
000001E1  0000              add [bx+si],al
000001E3  0000              add [bx+si],al
000001E5  0000              add [bx+si],al
000001E7  0000              add [bx+si],al
000001E9  0000              add [bx+si],al
000001EB  0000              add [bx+si],al
000001ED  0000              add [bx+si],al
000001EF  0000              add [bx+si],al
000001F1  0000              add [bx+si],al
000001F3  0000              add [bx+si],al
000001F5  0000              add [bx+si],al
000001F7  0000              add [bx+si],al
000001F9  0000              add [bx+si],al
000001FB  0000              add [bx+si],al
000001FD  0055AA            add [di-0x56],dl
