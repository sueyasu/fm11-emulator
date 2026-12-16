; FM-11 ROM8 machine-language monitor (8088 / V20).
; SPDX-License-Identifier: MIT
bits 16
cpu 8086
org 0
; On 8088 a conditional jump is short only. Use an inverse
; condition over a near jump for nonlocal editor branches.
%macro long_jcc 2
    %1 %%skip
    jmp near %2
%%skip:
%endmacro
linebuf equ 0x1000
target equ 0x1040
selected equ 0x1042
databyte equ 0x1044
page equ 0x1045
cellindex equ 0x1047
mode equ 0x1048
pending equ 0x1049
rownum equ 0x104a
editstream equ 0x104b
cache equ 0x1100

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
    mov word [page],0x2000
    mov [cellindex],al
    mov [mode],al
    mov dx,0xfd02
    mov al,0x80
    out dx,al
    mov al,0x0c
    call putc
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
; Screen: rows 2..17, hex column 11, ASCII column 60.
dump:
    call skip_spaces
    test al,al
    long_jcc jnz, screen
    call hex16
    long_jcc jnc, dump_bad
    push ax
    call skip_spaces
    test al,al
    pop ax
    long_jcc jz, dump_bad
    mov [page],ax
    mov byte [cellindex],0
    mov byte [mode],0
    jmp screen
dump_bad:
    jmp error
screen:
    mov byte [pending],0xff
    mov ax,[selected]
    mov es,ax
    call draw_page
screen_wait:
    call cursor_pos
    call rawkey
    test ah,ah
    long_jcc jz, screen_special
    cmp al,0x1b
    long_jcc jne, screen_exit
    cmp al,9
    long_jcc jne, screen_tab
    cmp byte [mode],0
    long_jcc je, ascii_input
    call nibble
    long_jcc jnc, screen_wait
    cmp byte [pending],0xff
    long_jcc je, second_digit
    shl al,1
    shl al,1
    shl al,1
    shl al,1
    mov [pending],al
    call hex_position
    mov al,[pending]
    shr al,1
    shr al,1
    shr al,1
    shr al,1
    call print_nibble
    jmp screen_wait
second_digit:
    or al,[pending]
    jmp screen_write
ascii_input:
    cmp al,0x20
    long_jcc jae, screen_wait
    cmp al,0x7e
    long_jcc jbe, screen_wait
screen_write:
    call cell_address
    mov [es:di],al
    mov al,[es:di]
    mov [cache+bx],al
    mov byte [pending],0xff
    call draw_cell
    jmp screen_right
screen_special:
    cmp ah,1
    long_jcc je, screen_wait
    cmp al,0x15
    long_jcc jne, screen_home
    cmp al,0x16
    long_jcc jne, screen_up
    cmp al,0x17
    long_jcc jne, screen_down
    cmp al,0x18
    long_jcc jne, screen_left
    cmp al,0x19
    long_jcc jne, screen_right
    cmp al,0x36
    long_jcc jne, screen_pgup
    cmp al,0x37
    long_jcc jne, screen_pgdn
    jmp screen_wait
screen_home:
    call cancel_digit
    mov byte [cellindex],0
    jmp screen_wait
screen_up:
    mov al,16
    jmp move_back
screen_left:
    mov al,1
move_back:
    push ax
    call cancel_digit
    pop ax
    sub [cellindex],al
    long_jcc jnc, page_back
    jmp screen_wait
screen_down:
    mov al,16
    jmp move_forward
screen_right:
    mov al,1
move_forward:
    push ax
    call cancel_digit
    pop ax
    add [cellindex],al
    long_jcc jnc, page_forward
    jmp screen_wait
screen_pgup:
    call cancel_digit
page_back:
    sub word [page],0x100
    jmp screen
screen_pgdn:
    call cancel_digit
page_forward:
    add word [page],0x100
    jmp screen
screen_tab:
    call cancel_digit
    xor byte [mode],1
    call draw_mode
    jmp screen_wait
screen_exit:
    call cancel_digit
    mov al,0x0c
    call putc
    jmp prompt
cancel_digit:
    cmp byte [pending],0xff
    je .done
    mov byte [pending],0xff
    call draw_cell
.done:
    ret

; DI=target offset, BX=zero extended page index. Preserve AX.
cell_address:
    xor bx,bx
    mov bl,[cellindex]
    mov di,[page]
    add di,bx
    ret
; AH=row, AL=column. Native absolute cursor control.
position:
    push ax
    mov al,0x12
    call putc
    pop ax
    call putc
    mov al,ah
    jmp putc
cell_coordinates:
    mov al,[cellindex]
    mov ah,al
    and al,15
    shr ah,1
    shr ah,1
    shr ah,1
    shr ah,1
    add ah,2
    ret
hex_coordinates:
    call cell_coordinates
    mov dl,al
    shl al,1
    add al,dl
    add al,11
    ret
hex_position:
    call hex_coordinates
    jmp position
ascii_coordinates:
    call cell_coordinates
    add al,60
    ret
ascii_position:
    call ascii_coordinates
    jmp position
cursor_pos:
    cmp byte [mode],0
    long_jcc je, ascii_position
    call hex_coordinates
    cmp byte [pending],0xff
    je .first
    inc al
.first:
    jmp position
; One native counted output (03h) updates both representations.
draw_cell:
    call cell_address
    mov byte [editstream],0x12
    mov byte [editstream+5],0x12
    call hex_coordinates
    mov [editstream+1],ax
    call ascii_coordinates
    mov [editstream+6],ax
    mov al,[cache+bx]
    shr al,1
    shr al,1
    shr al,1
    shr al,1
    call hex_digit
    mov [editstream+3],al
    mov al,[cache+bx]
    and al,15
    call hex_digit
    mov [editstream+4],al
    mov al,[cache+bx]
    call ascii_char
    mov [editstream+8],al
    jmp put_editstream
ascii_char:
    cmp al,0x20
    jb .dot
    cmp al,0x7e
    jbe .done
.dot:
    mov al,'.'
.done:
    ret
print_ascii:
    call ascii_char
    jmp putc

; Native command 03h: count at +3, data at +4. No continuation.
put_editstream:
    push ax
    push dx
    push cx
    push si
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
    mov al,3
    out dx,al
    inc dx
    mov al,9
    out dx,al
    inc dx
    mov si,editstream
    mov cx,9
.copy:
    lodsb
    out dx,al
    inc dx
    loop .copy
    mov dx,0xfd05
    xor al,al
    out dx,al
.done:
    in al,dx
    test al,0x80
    jnz .done
    pop si
    pop cx
    pop dx
    pop ax
    ret

draw_page:
    mov al,0x0c
    call putc
    xor ax,ax
    call position
    mov si,screen_title
    call puts
    mov di,[page]
    mov bx,cache
    mov byte [rownum],0
.row:
    mov ah,[rownum]
    add ah,2
    xor al,al
    call position
    mov ax,[selected]
    call print_word
    mov al,':'
    call putc
    mov ax,di
    call print_word
    mov al,':'
    call putc
    mov al,' '
    call putc
    mov cx,16
.hex:
    mov al,[es:di]
    inc di
    mov [bx],al
    inc bx
    call print_byte
    mov al,' '
    call putc
    loop .hex
    mov al,'|'
    call putc
    sub bx,16
    mov cx,16
.ascii:
    mov al,[bx]
    inc bx
    call print_ascii
    loop .ascii
    mov al,'|'
    call putc
    inc byte [rownum]
    cmp byte [rownum],16
    jne .row
    mov ax,20*256
    call position
    mov si,screen_keys
    call puts
    mov ax,21*256
    call position
    mov si,screen_keys2
    call puts
draw_mode:
    mov ax,19*256
    call position
    mov si,mode_hex
    cmp byte [mode],0
    je .print
    mov si,mode_ascii
.print:
    jmp puts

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
    call rawkey
    test ah,ah
    jnz getc
    ret
rawkey:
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
    call hex_digit
    jmp putc
hex_digit:
    add al,'0'
    cmp al,'9'
    jbe .digit
    add al,7
.digit:
    ret
banner: db 'FM-11 Machine Monitor (8088/V20)',13,10,0
prompt_text: db '> ',0
help_text: db 'D [addr]     Screen dump/edit',13,10
           db 'E addr byte  Edit byte',13,10
           db 'G addr       Go',13,10
           db 'S segment    Select segment',13,10
           db '? or H       Help',13,10,0
error_text: db '?',13,10,0
screen_title: db 'MEMORY DUMP / EDIT',0
screen_keys: db 'Arrows: Move  PgUp/PgDn: Page  Home: First byte',0
screen_keys2: db 'Tab: HEX/ASCII  Esc: Exit',0
mode_hex: db 'Mode: HEX (2 digits) ',0
mode_ascii: db 'Mode: ASCII          ',0
times 4096-($-$$) db 0xff
