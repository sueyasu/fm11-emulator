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
tape_addr equ 0x1060
tape_len equ 0x1062
tape_end equ 0x1064
tape_left equ 0x1066
tape_dest equ 0x1068
relocate equ 0x106a
tape_sum equ 0x106b
chunk equ 0x106c
rxdata equ 0x106d
rxcount equ 0x106e
label_present equ 0x106f
label_name equ 0x1070
skip_record equ 0x1078
tape_version equ 0x1079
found_name equ 0x107a ; 8 received bytes, separate from search label
found_pending equ 0x1082 ; checksum-verified name not yet reported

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
    mov byte [found_pending],0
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
    cmp al,'L'
    je load_dispatch
    cmp al,'S'
    je segment_dispatch
error:
    mov si,error_text
    call puts
    jmp prompt
go_dispatch:
    jmp go
load_dispatch:
    jmp load_command
segment_dispatch:
    mov al,[si]
    and al,0xdf
    cmp al,'A'
    jne .segment
    mov al,[si+1]
    and al,0xdf
    cmp al,'V'
    jne .segment
    jmp save_command
.segment:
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

; MON-3: private monitor tape format with native FM-family FSK.
save_command:
    mov al,[si]
    inc si
    and al,0xdf
    cmp al,'A'
    long_jcc je, error
    mov al,[si]
    inc si
    and al,0xdf
    cmp al,'V'
    long_jcc je, error
    mov al,[si]
    inc si
    and al,0xdf
    cmp al,'E'
    long_jcc je, error
    cmp byte [si],' '
    long_jcc je, error
    call hex16
    long_jcc jnc, error
    mov [tape_addr],ax
    cmp byte [si],' '
    long_jcc je, error
    call hex16
    long_jcc jnc, error
    sub ax,[tape_addr]
    long_jcc jnc, error
    inc ax
    long_jcc jnz, error
    mov [tape_len],ax
    call parse_label
    long_jcc jnc, error
    call tape_range
    long_jcc jnc, error
    mov ax,[selected]
    mov es,ax
    mov si,tape_saving_text
    call puts
    call tape_start
    mov cx,512
.leader:
    mov al,1
    call tx_bit
    loop .leader
    mov si,tape_magic
    mov cx,3
.magic:
    mov al,[cs:si]
    inc si
    call tx_byte
    loop .magic
    mov al,'3'
    cmp byte [label_present],0
    je .version
    inc al
.version:
    call tx_byte
    mov byte [tape_sum],0
    mov ax,[tape_addr]
    call tx_word
    mov ax,[tape_len]
    call tx_word
    cmp byte [label_present],0
    je .checksum
    mov si,label_name
    mov cx,8
.name:
    lodsb
    call tx_checked
    loop .name
.checksum:
    mov al,[tape_sum]
    call tx_byte
    mov ax,[tape_len]
    mov [tape_left],ax
    mov di,[tape_addr]
.block:
    call tape_abort
    long_jcc jnc, tape_error
    call tape_chunk
    mov cx,32
.gap:
    mov al,1
    call tx_bit
    loop .gap
    mov byte [tape_sum],0
    xor cx,cx
    mov cl,[chunk]
.data:
    mov al,[es:di]
    inc di
    call tx_checked
    loop .data
    mov al,[tape_sum]
    call tx_byte
    call tape_advance
    jnz .block
    mov cx,16
.trailer:
    mov al,1
    call tx_bit
    loop .trailer
    jmp tape_ok

load_command:
    mov al,[si]
    inc si
    and al,0xdf
    cmp al,'O'
    long_jcc je, error
    mov al,[si]
    inc si
    and al,0xdf
    cmp al,'A'
    long_jcc je, error
    mov al,[si]
    inc si
    and al,0xdf
    cmp al,'D'
    long_jcc je, error
    mov byte [relocate],0
    mov al,[si]
    test al,al
    jz .label
    cmp al,' '
    long_jcc je, error
    call skip_spaces
    test al,al
    jz .label
    cmp al,'@'
    je .label
    call hex16
    long_jcc jnc, error
    mov [tape_dest],ax
    inc byte [relocate]
.label:
    call parse_label
    long_jcc jnc, error
.start:
    mov ax,[selected]
    mov es,ax
    mov si,tape_loading_text
    call puts
    call tape_start
.next:
    mov byte [skip_record],0
    call rx_sync
    long_jcc jnc, tape_error
    mov si,tape_magic
    mov cx,3
.magic:
    call rx_byte
    long_jcc jnc, tape_error
    cmp al,[cs:si]
    long_jcc je, tape_error
    inc si
    loop .magic
    call rx_byte
    long_jcc jnc, tape_error
    cmp al,'3'
    je .version
    cmp al,'4'
    long_jcc je, tape_error
.version:
    mov [tape_version],al
    mov byte [tape_sum],0
    call rx_word
    long_jcc jnc, tape_error
    mov [tape_addr],ax
    call rx_word
    long_jcc jnc, tape_error
    mov [tape_len],ax
    cmp byte [tape_version],'4'
    je .name_start
    mov al,[label_present]
    mov [skip_record],al
    jmp .checksum
.name_start:
    mov si,label_name
    mov cx,8
.name:
    call rx_checked
    long_jcc jnc, tape_error
    mov [si+found_name-label_name],al
    cmp byte [label_present],0
    je .advance_name
    cmp al,[si]
    je .advance_name
    inc byte [skip_record]
.advance_name:
    inc si
    loop .name
.checksum:
    call rx_byte
    long_jcc jnc, tape_error
    cmp al,[tape_sum]
    long_jcc je, tape_error
    cmp byte [tape_version],'4'
    jne .validate
    inc byte [found_pending]
.validate:
    cmp word [tape_len],0
    long_jcc jne, tape_error
    cmp byte [skip_record],0
    jne .valid
    cmp byte [relocate],0
    je .range
    mov ax,[tape_dest]
    mov [tape_addr],ax
.range:
    call tape_range
    long_jcc jnc, tape_error
    call load_guard
    long_jcc jnc, tape_error
.valid:
    mov ax,[tape_len]
    mov [tape_left],ax
    mov di,[tape_addr]
.block:
    call tape_abort
    long_jcc jnc, tape_error
    call tape_chunk
    call rx_sync
    long_jcc jnc, tape_error
    mov byte [tape_sum],0
    mov si,cache
    xor cx,cx
    mov cl,[chunk]
.data:
    call rx_checked
    long_jcc jnc, tape_error
    mov [si],al
    inc si
    loop .data
    call rx_byte
    long_jcc jnc, tape_error
    cmp al,[tape_sum]
    long_jcc je, tape_error
    cmp byte [skip_record],0
    jne .advance
    mov si,cache
    xor cx,cx
    mov cl,[chunk]
.copy:
    lodsb
    mov [es:di],al
    cmp al,[es:di]
    long_jcc je, tape_error
    inc di
    loop .copy
.advance:
    call tape_advance
    long_jcc jz, load_command.block
    cmp byte [skip_record],0
    long_jcc jne, tape_ok
    ; Record consumed: report during trailer/next long leader,
    ; leaving the motor running.
    call report_label
    jmp load_command.next

; Report a checksum-verified name once. A matched record or error
; has already stopped the motor; a skipped record never stops it.
report_label:
    cmp byte [found_pending],0
    je .return
    mov byte [found_pending],0
    mov si,tape_found_text
    call puts
    mov si,found_name
    mov cx,8
.char:
    lodsb
    cmp al,0x20
    je .done
    jb .invalid
    cmp al,0x7e
    jbe .print
.invalid:
    mov al,'?'
.print:
    call putc
    loop .char
.done:
    call newline
.return:
    ret

; Optional @NAME, 1..8 ASCII characters, case insensitive.
; Do not use ES (the selected load/save segment).
parse_label:
    mov byte [label_present],0
    mov bx,label_name
    mov cx,8
.pad:
    mov byte [bx],' '
    inc bx
    loop .pad
    call skip_spaces
    test al,al
    jz .ok
    cmp al,'@'
    jne .bad
    inc si
    mov bx,label_name
    mov cx,8
.char:
    lodsb
    test al,al
    jz .end
    cmp al,' '
    je .end
    cmp al,'a'
    jb .upper
    cmp al,'z'
    ja .upper
    and al,0xdf
.upper:
    cmp al,'_'
    je .store
    cmp al,'-'
    je .store
    cmp al,'0'
    jb .bad
    cmp al,'9'
    jbe .store
    cmp al,'A'
    jb .bad
    cmp al,'Z'
    ja .bad
.store:
    jcxz .bad
    mov [bx],al
    inc bx
    dec cx
    inc byte [label_present]
    jmp .char
.end:
    cmp byte [label_present],0
    je .bad
    dec si
    call skip_spaces
    test al,al
    jnz .bad
.ok:
    clc
    ret
.bad:
    stc
    ret

tape_range:
    mov ax,[tape_len]
    test ax,ax
    jz .bad
    dec ax
    add ax,[tape_addr]
    jc .bad
    mov [tape_end],ax
    clc
    ret
.bad:
    stc
    ret
; Compute the physical interval, allowing a segment base plus
; offset to alias low memory but rejecting a crossing of 1 MiB.
; Keep monitor RAM (including stack) protected even for aliases.
load_guard:
    mov ax,[selected]
    xor dx,dx
    mov cx,4
.shift:
    shl ax,1
    rcl dx,1
    loop .shift
    add ax,[tape_addr]
    adc dx,0
    and dx,15
    mov bx,ax
    mov cx,dx
    mov si,[tape_len]
    dec si
    add ax,si
    adc dx,0
    cmp dx,16
    jae .bad
    ; Installed RAM is in 128-KiB granules. Conservatively
    ; guard the low monitor ranges in each possible mirror window.
    test cx,1
    jz .even
    cmp cx,dx
    je .safe
    cmp ax,0x1000
    jae .bad
    jmp .safe
.even:
    cmp bx,0x11ff
    ja .stack
    cmp cx,dx
    jne .bad
    cmp ax,0x1000
    jae .bad
.stack:
    cmp bx,0x3eff
    ja .safe
    cmp cx,dx
    jne .bad
    cmp ax,0x3e00
    jae .bad
.safe:
    clc
    ret
.bad:
    stc
    ret

tape_chunk:
    mov ax,[tape_left]
    cmp ax,128
    jbe .store
    mov al,128
.store:
    mov [chunk],al
    ret
tape_advance:
    xor ax,ax
    mov al,[chunk]
    sub [tape_left],ax
    ret
tape_start:
    mov dx,0xfd39
    xor al,al
    out dx,al
    dec dx
    mov al,2
    out dx,al
    mov dx,0xfd00
    out dx,al
    ret
tape_stop:
    mov dx,0xfd00
    xor al,al
    out dx,al
    ret
tape_ok:
    call tape_stop
    call report_label
    mov si,tape_ok_text
    call puts
    mov ax,[selected]
    call print_word
    mov al,':'
    call putc
    mov ax,[tape_end]
    sub ax,[tape_len]
    inc ax
    call print_word
    mov al,'-'
    call putc
    mov ax,[tape_end]
    call print_word
    call newline
    jmp prompt
tape_error:
    call tape_stop
    call report_label
    mov si,tape_error_text
    call puts
    jmp prompt
tape_abort:
    mov dx,0xfd03
    in al,dx
    test al,0x40
    jz .continue
    mov dx,0xfd00
    in al,dx
    mov ah,al
    inc dx
    in al,dx
    test ah,ah
    jnz .continue
    cmp al,0x1b
    jne .continue
    stc
    ret
.continue:
    clc
    ret

; AL=zero or one. Preserve AX/BX/DX.
tx_bit:
    push ax
    push bx
    push dx
    mov bx,424
    test al,al
    jz .period
    mov bx,848
.period:
    mov dx,0xfd00
    mov al,2
    out dx,al
    call tx_half
    mov dx,0xfd00
    mov al,3
    out dx,al
    call tx_half
    pop dx
    pop bx
    pop ax
    ret
tx_half:
    mov dx,0xfd3e
    mov al,bh
    out dx,al
    inc dx
    mov al,bl
    out dx,al
    mov dx,0xfd39
.wait:
    in al,dx
    test al,4
    jz .wait
    ret
tx_byte:
    push ax
    push bx
    push cx
    mov bl,al
    xor al,al
    call tx_bit
    mov cx,8
.data:
    mov al,bl
    and al,1
    call tx_bit
    shr bl,1
    loop .data
    mov al,1
    call tx_bit
    call tx_bit
    pop cx
    pop bx
    pop ax
    ret
tx_checked:
    add [tape_sum],al
    jmp tx_byte
tx_word:
    push ax
    mov al,ah
    call tx_checked
    pop ax
    jmp tx_checked

rx_sync:
    ; Bounded search through up to about two seconds of silence.
    push cx
    mov cx,256
.try:
    call rx_arm
    call rx_high
    jc .retry
    call rx_low
    jnc .ok
.retry:
    call tape_abort
    jc .bad
    loop .try
.bad:
    stc
    pop cx
    ret
.ok:
    clc
    pop cx
    ret
rx_arm:
    mov dx,0xfd3e
    mov al,0x40
    out dx,al
    inc dx
    xor al,al
    out dx,al
    ret
rx_high:
    mov dx,0xfd39
    in al,dx
    test al,4
    jnz rx_bad
    mov dx,0xfd02
    in al,dx
    test al,0x80
    jz rx_high
    clc
    ret
rx_low:
    mov dx,0xfd39
    in al,dx
    test al,4
    jnz rx_bad
    mov dx,0xfd02
    in al,dx
    test al,0x80
    jnz rx_low
    clc
    ret
rx_bad:
    stc
    ret
rx_bit:
    call rx_arm
    call rx_high
    jc rx_bad
    call rx_low
    jc rx_bad
    mov dx,0xfd3e
    in al,dx
    mov ah,al
    inc dx
    in al,dx
    cmp ax,0x3ef0
    ja rx_bad
    cmp ax,0x3600
    jb rx_bad
    cmp ax,0x3b08
    ja .zero
    mov al,1
    clc
    ret
.zero:
    xor al,al
    ret
rx_byte:
    push cx
    mov cx,1024
.start:
    call rx_bit
    jc .bad
    test al,al
    jz .data_start
    loop .start
    jmp .bad
.data_start:
    mov byte [rxdata],0
    mov byte [rxcount],8
.data:
    call rx_bit
    jc .bad
    shr al,1
    rcr byte [rxdata],1
    dec byte [rxcount]
    jnz .data
    call rx_bit
    jc .bad
    test al,al
    jz .bad
    call rx_bit
    jc .bad
    test al,al
    jz .bad
    mov al,[rxdata]
    clc
    pop cx
    ret
.bad:
    stc
    pop cx
    ret
rx_checked:
    call rx_byte
    jc .done
    add [tape_sum],al
    clc
.done:
    ret
rx_word:
    call rx_checked
    jc .done
    mov bh,al
    call rx_checked
    jc .done
    mov ah,bh
.done:
    ret

tape_magic: db 1,0x3c,'M'
tape_saving_text: db 'CMT SAVE...',13,10,0
tape_loading_text: db 'CMT LOAD...',13,10,0
tape_found_text: db 'Found ',0
tape_ok_text: db 'CMT OK ',0
tape_error_text: db 'CMT ERROR',13,10,0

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
           db 'LOAD [addr] [@name] CMT load',13,10
           db 'SAVE a b [@name] CMT save',13,10
           db '? or H       Help',13,10,0
error_text: db '?',13,10,0
screen_title: db 'MEMORY DUMP / EDIT',0
screen_keys: db 'Arrows: Move  PgUp/PgDn: Page  Home: First byte',0
screen_keys2: db 'Tab: HEX/ASCII  Esc: Exit',0
mode_hex: db 'Mode: HEX (2 digits) ',0
mode_ascii: db 'Mode: ASCII          ',0
times 4096-($-$$) db 0xff
