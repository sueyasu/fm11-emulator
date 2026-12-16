; FM-11 ROM8 machine-language monitor (8088 / V20).
; SPDX-License-Identifier: MIT
bits 16
cpu 8086
org 0
linebuf equ 0x1000
target equ 0x1040
selected equ 0x1042
databyte equ 0x1044

    jmp short start
    nop
    db 'ROM8'
start:
    cli
    xor ax,ax
    mov ss,ax
    mov sp,0x3f00
    mov ds,ax
    mov es,ax
    cld
    mov [selected],ax
    mov dx,0xfd02
    mov al,0x80
    out dx,al
    mov si,banner
    call puts
prompt:
    mov si,prompt_text
    call puts
    call getline
    jc error
    mov si,linebuf
    call skip_spaces
    test al,al
    jz prompt
    inc si
    cmp al,'?'
    je help
    and al,0xdf
    cmp al,'H'
    je help
    cmp al,'D'
    je dump
    cmp al,'E'
    je edit
    cmp al,'G'
    je go_dispatch
    cmp al,'S'
    je segment_dispatch
error:
    mov si,error_text
    call puts
    jmp prompt
go_dispatch:
    jmp go
segment_dispatch:
    jmp set_segment
help:
    call skip_spaces
    test al,al
    jnz error
    mov si,help_text
    call puts
    jmp prompt
dump:
    call hex16
    jc error
    mov [target],ax
    call skip_spaces
    test al,al
    jnz error
    mov ax,[selected]
    mov es,ax
    call print_word
    mov al,':'
    call putc
    mov ax,[target]
    call print_word
    mov di,ax
    mov al,':'
    call putc
    mov cx,16
.dump_loop:
    mov al,' '
    call putc
    mov al,[es:di]
    inc di
    call print_byte
    loop .dump_loop
    call newline
    jmp prompt
edit:
    call hex16
    jc .bad
    mov [target],ax
    cmp byte [si],' '
    jne .bad
    call hex16
    jc .bad
    cmp ax,0xff
    ja .bad
    mov [databyte],al
    call skip_spaces
    test al,al
    jnz .bad
    mov ax,[selected]
    mov es,ax
    mov di,[target]
    mov al,[databyte]
    mov [es:di],al
    jmp prompt
.bad:
    jmp error
go:
    call hex16
    jc .bad
    mov [target],ax
    call skip_spaces
    test al,al
    jnz .bad
    push word [selected]
    push word [target]
    mov ax,[selected]
    mov ds,ax
    mov es,ax
    retf
.bad:
    jmp error
set_segment:
    call hex16
    jc .bad
    mov [target],ax
    call skip_spaces
    test al,al
    jnz .bad
    mov ax,[target]
    mov [selected],ax
    jmp prompt
.bad:
    jmp error

getc:
    push dx
.wait:
    mov dx,0xfd03
    in al,dx
    test al,0x40
    jz .wait
    mov dx,0xfd00
    in al,dx
    mov ah,al
    inc dx
    in al,dx
    test ah,ah
    jnz .wait
    pop dx
    ret

; AL=character. Preserve AX/DX and all other general registers.
putc:
    push ax
    push dx
    mov ah,al
    mov dx,0xfd05
.ready:
    in al,dx
    test al,0x80
    jnz .ready
    mov al,0x80
    out dx,al
.halt:
    in al,dx
    test al,0x80
    jz .halt
    mov dx,0xfc80
    xor al,al
    out dx,al
    inc dx
    out dx,al
    inc dx
    mov al,0x12
    out dx,al
    inc dx
    mov al,ah
    out dx,al
    inc dx
    xor al,al
    out dx,al
    mov dx,0xfd05
    out dx,al
.done:
    in al,dx
    test al,0x80
    jnz .done
    pop dx
    pop ax
    ret
puts:
    mov al,[cs:si]
    inc si
    test al,al
    jz .done
    call putc
    jmp puts
.done:
    ret
newline:
    mov al,13
    call putc
    mov al,10
    jmp putc
getline:
    mov di,linebuf
.next:
    call getc
    cmp al,13
    je .done
    cmp al,8
    je .back
    cmp al,0x20
    jb .next
    cmp al,0x7e
    ja .next
    cmp di,linebuf+63
    je .overflow
    mov [di],al
    inc di
    call putc
    jmp .next
.back:
    cmp di,linebuf
    je .next
    dec di
    mov al,8
    call putc
    mov al,' '
    call putc
    mov al,8
    call putc
    jmp .next
.done:
    mov byte [di],0
    call newline
    clc
    ret
.overflow:
    call getc
    cmp al,13
    jne .overflow
    call newline
    stc
    ret
skip_spaces:
    mov al,[si]
    cmp al,' '
    jne .done
    inc si
    jmp skip_spaces
.done:
    ret
; One to four hex digits; AX=result, CF=1 on invalid input.
hex16:
    call skip_spaces
    xor dx,dx
    xor cx,cx
.next:
    mov al,[si]
    call nibble
    jc .end
    cmp cx,4
    je .bad
    inc si
    inc cx
    shl dx,1
    shl dx,1
    shl dx,1
    shl dx,1
    or dl,al
    jmp .next
.end:
    jcxz .bad
    mov al,[si]
    test al,al
    jz .ok
    cmp al,' '
    jne .bad
.ok:
    mov ax,dx
    clc
    ret
.bad:
    stc
    ret
nibble:
    cmp al,'0'
    jb .bad
    cmp al,'9'
    ja .alpha
    sub al,'0'
    clc
    ret
.alpha:
    and al,0xdf
    cmp al,'A'
    jb .bad
    cmp al,'F'
    ja .bad
    sub al,'A'-10
    clc
    ret
.bad:
    stc
    ret
print_word:
    push ax
    mov al,ah
    call print_byte
    pop ax
    jmp print_byte
print_byte:
    push ax
    shr al,1
    shr al,1
    shr al,1
    shr al,1
    call print_nibble
    pop ax
    push ax
    and al,15
    call print_nibble
    pop ax
    ret
print_nibble:
    add al,'0'
    cmp al,'9'
    jbe .digit
    add al,7
.digit:
    jmp putc
banner: db 'FM-11 Machine Monitor (8088/V20)',13,10,0
prompt_text: db '> ',0
help_text: db 'D addr       Dump 16 bytes',13,10
           db 'E addr byte  Edit byte',13,10
           db 'G addr       Go',13,10
           db 'S segment    Select segment',13,10
           db '? or H       Help',13,10,0
error_text: db '?',13,10,0
times 2048-($-$$) db 0xff
