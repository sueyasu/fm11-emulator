; SPDX-License-Identifier: MIT
; FM-11 bubble diagnostic: 8-page IPL, 24-page continuation.
; Only the last 16 pages are written, then restored.
bits 16
cpu 8086
org 0
page equ 0x1000
base equ 0x1002
cmd equ 0x1004
result equ 0x1005
checkpg equ 0x1006
buffer equ 0x1400
other equ 0x1800

    jmp 0x07c0:start
start:
    cli
    cld
    xor ax,ax
    mov ss,ax
    mov sp,0x7000
    push cs
    pop ds
    push cs
    pop es
    mov byte [result],0
    mov dx,0xfd23
    in al,dx
    not al
    and al,3
    xor ah,ah
    mov cl,14
    shl ax,cl
    mov [base],ax
    mov word [page],8
    mov bx,0x7e00
    mov cx,24
    call read
    jnc loaded_stage
    jmp fail
loaded_stage:
    jmp stage2

; BX = physical destination/source below 64 KiB, CX = page count.
read:
    mov byte [cmd],0x41
    jmp short transfer
write:
    mov byte [cmd],0x42
transfer:
    mov ax,[page]
    add ax,[base]
    mov dx,0xfdd4
    xchg al,ah
    out dx,al
    inc dx
    mov al,ah
    out dx,al
    inc dx
    mov ax,cx
    mov al,ah
    out dx,al
    inc dx
    mov al,cl
    out dx,al
    mov ax,cx
    mov cl,6
    shl ax,cl
    dec ax
    mov si,ax
    mov al,7
    out 0x1a,al
    out 0x1c,al
    mov ax,bx
    out 0x16,al
    mov al,ah
    out 0x16,al
    xor al,al
    out 0x23,al
    mov ax,si
    out 0x17,al
    mov al,ah
    out 0x17,al
    mov al,0x47
    cmp byte [cmd],0x42
    jne direction
    mov al,0x4b
direction:
    out 0x1b,al
    mov al,3
    out 0x1a,al
    mov dx,0xfdd1
    mov al,[cmd]
    out dx,al
    inc dx
    mov cx,0xffff
wait_status:
    in al,dx
    test al,0x80
    jnz done
    loop wait_status
    jmp short ioerr
done:
    test al,2
    jnz ioerr
    in al,0x18
    test al,8
    jz ioerr
    clc
    ret
ioerr:
    stc
    ret

puts:
    lodsb
    test al,al
    jz puts_done
    mov ah,al
    mov dx,0xfd05
ready:
    in al,dx
    test al,0x80
    jnz ready
    mov al,0x80
    out dx,al
halt:
    in al,dx
    test al,0x80
    jz halt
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
released:
    in al,dx
    test al,0x80
    jnz released
    jmp puts
puts_done:
    ret
fail:
    mov si,failmsg
    call puts
    mov byte [result],0xee
stop:
    jmp stop
failmsg: db "BUBBLE TEST FAIL",13,10,0
times 512-($-$$) db 0xff

stage2:
    mov si,banner
    call puts
    mov word [page],0
scan:
    mov bx,0x9000
    mov cx,16
    call read
    jnc read_ok
    jmp fail
read_ok:
    mov ax,[page]
    cmp ax,32
    jae verify_pattern
    xor si,si
    test ax,ax
    jz loaded
    mov si,1024
loaded:
    mov di,buffer
    mov cx,1024
    repe cmpsb
    je next
    jmp fail
verify_pattern:
    mov [checkpg],ax
    mov si,buffer
page_loop:
    mov ax,[checkpg]
    xchg al,ah
    cmp ax,[si]
    je header_ok
    jmp fail
header_ok:
    add si,2
    xor al,ah
    mov cx,62
byte_loop:
    cmp al,[si]
    je byte_ok
    jmp fail
byte_ok:
    inc al
    inc si
    loop byte_loop
    inc word [checkpg]
    cmp si,0x1800
    jb page_loop
next:
    add word [page],16
    cmp word [page],2048
    jb scan
    mov si,readmsg
    call puts
    mov word [page],2032
    call invert
    call writecheck
    call invert
    call writecheck
    mov si,passmsg
    call puts
    mov byte [result],0xa5
    jmp stop
invert:
    mov si,buffer
    mov cx,1024
invloop:
    not byte [si]
    inc si
    loop invloop
    ret
writecheck:
    mov bx,0x9000
    mov cx,16
    call write
    jnc write_ok
    jmp fail
write_ok:
    mov bx,0x9400
    mov cx,16
    call read
    jnc verify_write
    jmp fail
verify_write:
    mov si,buffer
    mov di,other
    mov cx,1024
    repe cmpsb
    je compare_ok
    jmp fail
compare_ok:
    ret
banner: db "FM-11 BUBBLE TEST 8088",13,10,0
readmsg: db "READ 2048 PAGES OK",13,10,0
passmsg: db "WRITE/RESTORE OK - PASS",13,10,0
times 2048-($-$$) db 0xff
