00000000  FA                cli
00000001  31C0              xor ax,ax
00000003  8ED8              mov ds,ax
00000005  8EC0              mov es,ax
00000007  8ED0              mov ss,ax
00000009  BC007C            mov sp,0x7c00
0000000C  FB                sti
0000000D  8816A87D          mov [0x7da8],dl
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
00000026  A3B27D            mov [0x7db2],ax
00000029  88F0              mov al,dh
0000002B  40                inc ax
0000002C  A3B47D            mov [0x7db4],ax
0000002F  BE9F7D            mov si,0x7d9f
00000032  E85E01            call 0x193
00000035  B90900            mov cx,0x9
00000038  51                push cx
00000039  E86400            call 0xa0
0000003C  59                pop cx
0000003D  7211              jc 0x50
0000003F  88C8              mov al,cl
00000041  0430              add al,0x30
00000043  B40E              mov ah,0xe
00000045  CD10              int 0x10
00000047  E2EF              loop 0x38
00000049  E85400            call 0xa0
0000004C  7202              jc 0x50
0000004E  EB6D              jmp short 0xbd
00000050  8A16A87D          mov dl,[0x7da8]
00000054  C706B07D0100      mov word [0x7db0],0x1
0000005A  C706AE7D3F00      mov word [0x7dae],0x3f
00000060  66C706AA7D000001  mov dword [0x7daa],0x10000
         -00
00000069  E87B00            call 0xe7
0000006C  0F82EB00          jc near 0x15b
00000070  C706B07D4000      mov word [0x7db0],0x40
00000076  C706AE7D0002      mov word [0x7dae],0x200
0000007C  66C706AA7D000004  mov dword [0x7daa],0x40000
         -00
00000085  E85F00            call 0xe7
00000088  0F82CF00          jc near 0x15b
0000008C  67C7050000060053  mov word [dword 0x60000],0x4b53
         -4B
00000095  B04A              mov al,0x4a
00000097  B40E              mov ah,0xe
00000099  CD10              int 0x10
0000009B  EA00000010        jmp 0x1000:0x0
000000A0  B400              mov ah,0x0
000000A2  CD1A              int 0x1a
000000A4  89D3              mov bx,dx
000000A6  83C312            add bx,byte +0x12
000000A9  B401              mov ah,0x1
000000AB  CD16              int 0x16
000000AD  750C              jnz 0xbb
000000AF  B400              mov ah,0x0
000000B1  CD1A              int 0x1a
000000B3  89D0              mov ax,dx
000000B5  29D8              sub ax,bx
000000B7  78F0              js 0xa9
000000B9  F8                clc
000000BA  C3                ret
000000BB  F9                stc
000000BC  C3                ret
000000BD  8A16A87D          mov dl,[0x7da8]
000000C1  80F201            xor dl,0x1
000000C4  31C0              xor ax,ax
000000C6  8EC0              mov es,ax
000000C8  BB007C            mov bx,0x7c00
000000CB  B90100            mov cx,0x1
000000CE  30F6              xor dh,dh
000000D0  B80102            mov ax,0x201
000000D3  CD13              int 0x13
000000D5  720D              jc 0xe4
000000D7  813EFE7D55AA      cmp word [0x7dfe],0xaa55
000000DD  7505              jnz 0xe4
000000DF  EA007C0000        jmp 0x0:0x7c00
000000E4  E98F00            jmp 0x176
000000E7  8816A97D          mov [0x7da9],dl
000000EB  8B3EB07D          mov di,[0x7db0]
000000EF  8B36AE7D          mov si,[0x7dae]
000000F3  85F6              test si,si
000000F5  7462              jz 0x159
000000F7  89F8              mov ax,di
000000F9  31D2              xor dx,dx
000000FB  F736B27D          div word [0x7db2]
000000FF  42                inc dx
00000100  89D1              mov cx,dx
00000102  31D2              xor dx,dx
00000104  F736B47D          div word [0x7db4]
00000108  88D6              mov dh,dl
0000010A  88C5              mov ch,al
0000010C  B80007            mov ax,0x700
0000010F  8EC0              mov es,ax
00000111  31DB              xor bx,bx
00000113  8A16A97D          mov dl,[0x7da9]
00000117  B80102            mov ax,0x201
0000011A  CD13              int 0x13
0000011C  722C              jc 0x14a
0000011E  56                push si
0000011F  57                push di
00000120  66A1AA7D          mov eax,[0x7daa]
00000124  6689C3            mov ebx,eax
00000127  66C1E804          shr eax,byte 0x4
0000012B  8EC0              mov es,ax
0000012D  6683E30F          and ebx,byte +0xf
00000131  BE0070            mov si,0x7000
00000134  89DF              mov di,bx
00000136  B90001            mov cx,0x100
00000139  F3A5              rep movsw
0000013B  5F                pop di
0000013C  5E                pop si
0000013D  668106AA7D000200  add dword [0x7daa],0x200
         -00
00000146  47                inc di
00000147  4E                dec si
00000148  EBA9              jmp short 0xf3
0000014A  893EB07D          mov [0x7db0],di
0000014E  890EB27D          mov [0x7db2],cx
00000152  8916B47D          mov [0x7db4],dx
00000156  F9                stc
00000157  EB01              jmp short 0x15a
00000159  F8                clc
0000015A  C3                ret
0000015B  50                push ax
0000015C  B045              mov al,0x45
0000015E  B40E              mov ah,0xe
00000160  CD10              int 0x10
00000162  58                pop ax
00000163  88E0              mov al,ah
00000165  E81400            call 0x17c
00000168  A1B07D            mov ax,[0x7db0]
0000016B  86C4              xchg al,ah
0000016D  E80C00            call 0x17c
00000170  A1B07D            mov ax,[0x7db0]
00000173  E80600            call 0x17c
00000176  31C0              xor ax,ax
00000178  CD16              int 0x16
0000017A  CD19              int 0x19
0000017C  50                push ax
0000017D  C0E804            shr al,byte 0x4
00000180  E80300            call 0x186
00000183  58                pop ax
00000184  240F              and al,0xf
00000186  3C0A              cmp al,0xa
00000188  7202              jc 0x18c
0000018A  0407              add al,0x7
0000018C  0430              add al,0x30
0000018E  B40E              mov ah,0xe
00000190  CD10              int 0x10
00000192  C3                ret
00000193  AC                lodsb
00000194  08C0              or al,al
00000196  7406              jz 0x19e
00000198  B40E              mov ah,0xe
0000019A  CD10              int 0x10
0000019C  EBF5              jmp short 0x193
0000019E  C3                ret
0000019F  55                push bp
000001A0  53                push bx
000001A1  42                inc dx
000001A2  3A5B31            cmp bl,[bp+di+0x31]
000001A5  305D00            xor [di+0x0],bl
000001A8  0000              add [bx+si],al
000001AA  0000              add [bx+si],al
000001AC  0000              add [bx+si],al
000001AE  0000              add [bx+si],al
000001B0  0000              add [bx+si],al
000001B2  0000              add [bx+si],al
000001B4  0000              add [bx+si],al
000001B6  0000              add [bx+si],al
000001B8  0000              add [bx+si],al
000001BA  0000              add [bx+si],al
000001BC  0000              add [bx+si],al
000001BE  800101            add byte [bx+di],0x1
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
