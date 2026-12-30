; FM-11 8088 / NEC V20 compatible reset ROM, independent implementation.
; MIT license; no Fujitsu firmware bytes or decompiled code used.
;
; Linked at physical FF000h-FFFFFh (CS=FF00h). Reset vector FFFF0h.
; Boot DIP FD23h: bit 5=0 enables 2D, bit 6=0 enables 2HD,
;                 bit 7=0 enables MDC HDD, bit 4=0 enables bubble, bit 3=0 enables ROM.
; Priority: HDD -> 2HD -> 2D -> bubble -> ROM. ROM8 executes at F000:0000.
; 2D IPL: T0/H0/S1..S2 (2 x 256 bytes), physical 07C00h.
; 2HD IPL: T0/H0/S1..S4 (FM or MFM, actual sector lengths), physical 07C00h.
; HDD IPL: LBA0..1 (2 x 256 bytes), physical 07C00h.
; Disk IPLs enter at CS:IP = 07C0:0000.
; No destructive RAM test; clear detected RAM at boot.
;
; Depends only on the normal FM-11 I/O registers and DMA, NOT emulator HLE.
cpu 8086
bits 16
org 0

%define BOOT_SEG   0x07C0
%define BOOT_ADDR  0x7C00
%define DIPSW      0xFD23
%define DMA_FF     0x1C
%define DMA_ADDR   0x10
%define DMA_TC     0x18
%define DMA_MASK   0x1A
%define DMA_MODE   0x1B
%define DMA_BANK   0x20

; Public far-call table at FF00:0000..001E (three-byte near JMPs).
; Restore: AL=drive. Read: DS:DX -> parameter block:
; +1 status, +2 offset, +4 segment, +6 cylinder, +7 sector,
; +8 head, +9 drive, +11 density flag (2HD).
; Force E9 rel16 even when NASM can shorten the jump (e.g. NASM 3.01).
; Each public ABI entry must remain exactly three bytes.
start:
    jmp strict near reset
    jmp strict near restart
    jmp strict near api_read2d
    jmp strict near api_restore2d
    jmp strict near api_read2hd
    jmp strict near api_restore2hd
    jmp strict near api_string
    jmp strict near api_bubble_read
    jmp strict near api_bubble_reset
    jmp strict near api_hdd_read
    jmp strict near api_hdd_restore
reset:
    cli
    ; Identity mapping and stock PIC/PTM startup configuration.
    mov dx,0xFD98
    xor ax,ax
    mov cx,8
.mmr:
    out dx,al
    inc dx
    inc al
    loop .mmr
    mov al,0x1b
    out 0,al
    mov al,8
    out 1,al
    mov al,9
    out 1,al
    mov al,0xff
    out 1,al
    mov dx,0xfd39
    mov al,1
    out dx,al
    dec dx
    mov al,0x80
    out dx,al
    mov dx,0xfd3a
    xor al,al
    out dx,al
    inc dx
    mov al,4
    out dx,al
restart:
    cli
    xor ax,ax
    mov ss,ax
    mov sp,0x0f80
    mov ds,ax
    mov es,ax
    cld
    ; Master clear/mask DMA, then enable controller.
    mov al,4
    out 0x18,al
    out 0x1d,al
    mov al,0x0f
    out 0x1f,al
    mov al,0x20
    out 0x18,al
    call detect_ram
    ; Clear the detected banks, matching the stock restart initialization.
    ; No pushes or calls until the bank containing the stack is cleared.
    mov bp,ax
    mov bx,ax
    xor si,si
    xor ax,ax
.clear_bank:
    test bx,1
    jz .skip_bank
    mov es,si
    xor di,di
    mov cx,0x8000
    rep stosw
.skip_bank:
    add si,0x1000
    shr bx,1
    jnz .clear_bank
    mov es,ax
    mov sp,0x0f80
    mov [0x0f86],bp
    ; Keep text hidden until the display sub-CPU is ready and its
    ; native console has been cleared, including after a warm reset.
    mov dx,0xFDA0
    xor al,al
    out dx,al
    call init_display
    jc .display_done             ; leave hidden on timeout; still boot
    ; Stock 8088 ROM FF00:00DB enables all display planes with FFh.
    ; Japanese CP/M-86 draws full-width characters on graphics planes.
    mov dx,0xFDA0
    mov al,0xff
    out dx,al
    mov si,msg_banner
    call boot_message
.display_done:
    mov dx,DIPSW
    in al,dx
    mov bl,al                    ; preserve active-low boot DIP
    not al
    and al,3
    mov [0x0f85],al
    test bl,0x80
    jnz .nohdd
    mov si,msg_hdd
    call boot_attempt
    push bx
    call boothdd
    pop bx
    jnc .hdd_ok
    call boot_failed
    jmp .nohdd
.hdd_ok:
    jmp near enter_hdd
.nohdd:
    test bl,0x40
    jnz .no2hd
    mov si,msg_2hd
    call boot_attempt
    push bx
    call boot2hd
    pop bx
    jnc .2hd_ok
    call boot_failed
    jmp .no2hd
.2hd_ok:
    jmp near enter_2hd
.no2hd:
    test bl,0x20
    jnz .try_bubble
    mov si,msg_2d
    call boot_attempt
    call boot2d
    jc .2d_failed
    jmp near enter_2d
.2d_failed:
    call boot_failed
.try_bubble:
    mov dx,DIPSW
    in al,dx
    test al,0x10
    jnz .try_rom
    mov si,msg_bubble
    call boot_attempt
    mov word [0x0fc2],0
    mov word [0x0fc4],BOOT_SEG
    xor ax,ax
    mov al,[0x0f85]
    mov cl,11
    shl ax,cl
    mov [0x0fc6],ax
    mov word [0x0fc8],8
    mov dx,0x0fc0
    call bubble_read
    jc .bubble_failed
    mov bl,4
    jmp near boot_ipl
.bubble_failed:
    call boot_failed
.try_rom:
    mov dx,DIPSW                 ; 2D boot can clobber BX
    in al,dx
    test al,8
    jnz boot_failure
    mov si,msg_rom
    call boot_message
    mov ax,0xf000
    mov es,ax
    cmp word [es:3],0x4f52       ; RO
    jne .rom_failed
    cmp word [es:5],0x384d       ; M8
    jne .rom_failed
    jmp near enter_rom
.rom_failed:
    call boot_failed
boot_failure:
    mov si,msg_no_media
    call boot_message
    call boot_timer_restore
    ; All enabled devices absent or failed. Halt instead of running garbage.
    cli
.halt:
    hlt
    jmp .halt
enter_rom:
    mov si,msg_ok
    call boot_message
    call handoff_display
    call boot_timer_restore
    mov ax,[0x0f86]              ; same RAM-bank bitmap as the stock ROM8 entry
    mov sp,0x0f80
    jmp 0xf000:0
enter_hdd:
    mov bl,8
    jmp boot_ipl
enter_2hd:
    mov bl,2
    mov byte [0x0f82],4
    mov word [0x0f88],0x000f
    mov word [0x0f8c],0x000c
    jmp floppy_vectors
enter_2d:
    mov bl,1
    mov byte [0x0f82],2
    mov word [0x0f88],0x0009
    mov word [0x0f8c],0x0006
    mov word [0x0fc2],512
    mov byte [0x0fcb],0
floppy_vectors:
    mov byte [0x0f83],10
    mov word [0x0fc4],BOOT_SEG
    mov al,[0x0f82]
    mov [0x0fc7],al
    mov al,[0x0f85]
    mov [0x0fc9],al
    mov word [0x0f8a],0xff00
    mov word [0x0f8e],0xff00
boot_ipl:
    mov si,msg_ok
    call boot_message
    call handoff_display
    call boot_timer_restore
    mov [0x0f84],bl
    mov bh,[0x0f85]
    mov ax,[0x0f86]
    mov sp,0x1000
    jmp BOOT_SEG:0

; Clear asynchronous subsystem results before handing control to the
; disk IPL. The final CHARACTER OUT leaves 0Bh at FC83, which legacy
; CP/M interprets as an error status. Preserve the boot device in BX.
handoff_display:
    mov dx,0xfd05
    call boot_timer_start
.ready:
    in al,dx
    test al,0x80
    jz .halt
    call boot_timer_expired
    jz .ready
    ret
.halt:
    mov al,0x80
    out dx,al
    call boot_timer_start
.wait:
    in al,dx
    test al,0x80
    jnz .clear
    call boot_timer_expired
    jz .wait
    xor al,al
    out dx,al
    ret
.clear:
    mov dx,0xfc80
    mov al,0x80
    out dx,al
    inc dx
    xor al,al
    out dx,al
    inc dx
    out dx,al
    inc dx
    mov cx,0x30
.zero:
    out dx,al
    inc dx
    loop .zero
    mov dx,0xfd05
    out dx,al
    ret

; Stock AX bitmap: one bit per 64KiB of RAM. Probe contiguous RAM
; without destroying it or accepting the first mirror of low RAM.
; Assumes contiguous populated banks (the FM-11 emulator model).
detect_ram:
    push bx
    push cx
    push dx
    push si
    push es
    xor bx,bx
    mov dl,[0x0500]
    mov byte [0x0500],0x5a
    mov si,0x1000
    mov cx,1
    or bx,cx
.next:
    shl cx,1
    jz .done
    mov es,si
    mov dh,[es:0x0500]
    mov byte [es:0x0500],0xa5
    cmp byte [es:0x0500],0xa5
    jne .restore_done
    cmp byte [0x0500],0x5a
    jne .restore_done
    mov byte [es:0x0500],0x5a
    cmp byte [es:0x0500],0x5a
    jne .restore_done
    mov byte [es:0x0500],dh
    or bx,cx
    add si,0x1000
    jmp .next
.restore_done:
    mov byte [es:0x0500],dh
.done:
    mov [0x0500],dl
    mov ax,bx
    pop es
    pop si
    pop dx
    pop cx
    pop bx
    ret

; Initialize native text attributes (white), clear screen and home.
; Same CHARACTER OUT protocol as the FM-11 CP/M console driver.
init_display:
    mov ah,0x1B
    call display_char
    jc .done
    mov ah,'G'
    call display_char
    jc .done
    mov ah,7
    call display_char
    jc .done
    mov ah,0x16                 ; clear screen
    call display_char
    jc .done
    mov ah,0x0B                 ; home cursor
    call display_char
.done:
    ret

; AH=native character. CF indicates mailbox timeout.
display_char:
    mov dx,0xFD05
    call boot_timer_start
.ready:
    in al,dx
    test al,0x80
    jz .halt
    call boot_timer_expired
    jz .ready
    stc
    ret
.halt:
    mov al,0x80
    out dx,al
    call boot_timer_start
.wait_halt:
    in al,dx
    test al,0x80
    jnz .install
    call boot_timer_expired
    jz .wait_halt
    xor al,al
    out dx,al
    stc
    ret
.install:
    mov dx,0xFC80
    xor al,al
    out dx,al
    inc dx
    out dx,al
    inc dx
    mov al,0x12                 ; CHARACTER OUT
    out dx,al
    inc dx
    mov al,ah
    out dx,al
    inc dx
    xor al,al
    out dx,al
    mov dx,0xFD05
    out dx,al                   ; release sub-CPU
    call boot_timer_start
.complete:
    in al,dx
    test al,0x80
    jz .ok
    call boot_timer_expired
    jz .complete
    stc
    ret
.ok:
    clc
    ret

; Timer 3: 9600 external 19.2 kHz ticks = approximately 500 ms.
; Preserve AH (character), DX (mailbox port), and other caller registers.
boot_timer_start:
    push ax
    push dx
    mov dx,0xfd39
    xor al,al
    out dx,al                   ; select CR3 at FD38
    dec dx
    mov al,0x20                 ; single shot, no IRQ, external clock
    out dx,al
    mov ax,9599
    jmp short timer3_load

; FDC boot services use five 3-second intervals (15s total).
; The boot display setup already configured T3. After IPL handoff,
; T3 is in the default continuous external-clock mode, IRQ disabled.
; A blocking public ROM API reserves T3 in that mode (16-bit,
; external 19.2 kHz, no prescale/IRQ). It borrows only the T3 latch,
; never CR1/CR2/CR3. No timer writes on the immediate non-FDC paths.
fdc_timer_arm:
    push ax
    push dx
    mov ax,57599
    jmp short timer3_load
fdc_timer_release:
    push ax
    push dx
    mov ax,0xffff               ; restore IPL handoff latch and clear T3 flag
timer3_load:
    pushf
    cli                         ; protect the shared PTM MSB latch
    mov dx,0xfd3e
    xchg al,ah
    out dx,al
    inc dx
    mov al,ah
    out dx,al                   ; reload T3
    mov dl,0x39                 ; acknowledge stale timeout
    in al,dx
    mov dl,0x3e                 ; status then counter MSB clears flag
    in al,dx
    popf
    pop dx
    pop ax
    ret
boot_timer_expired:
    push ax
    push dx
    mov dx,0xfd39
    in al,dx
    test al,4                   ; ZF=1 until timer 3 expires
    pop dx
    pop ax
    ret

; Disk/bubble wait budget. CX counts hardware expiries (not polls).
api_disk_wait_start:
    mov cx,5
    jmp short fdc_timer_arm
api_disk_wait_pending:
    call boot_timer_expired
    jz .pending
    dec cx
    jz .expired
    call fdc_timer_arm
.pending:
    clc
    ret
.expired:
    stc
    ret

; Public string API runs after IPL handoff. Do not call boot_timer_start
; here: it would reprogram CR2/CR3 instead of just borrowing the latch.
api_string_timer_arm:
    push ax
    push dx
    mov ax,9599                 ; 500 ms
    jmp short timer3_load

; Restore the original compatible 8088 startup PTM configuration.
; Master reset removes the temporary timer and clears pending status.
boot_timer_restore:
    pushf
    push ax
    push dx
    mov dx,0xfd39
    mov al,1
    out dx,al
    dec dx
    out dx,al                   ; CR1 master reset
    inc dx
    xor al,al
    out dx,al                   ; select CR3
    dec dx
    out dx,al                   ; clear temporary timer mode
    mov dx,0xfd3e
    mov al,0xff
    out dx,al
    inc dx
    out dx,al                   ; restore T3 power-on latch
    mov dx,0xfd39
    mov al,1
    out dx,al                   ; select CR1 again
    dec dx
    mov al,0x80
    out dx,al                   ; original CR1
    mov dx,0xfd3a
    xor al,al
    out dx,al
    inc dx
    mov al,4
    out dx,al                   ; original timer 1 latch
    pop dx
    pop ax
    popf
    ret

; Boot-only output from CS:SI. Preserve caller registers and flags.
boot_message:
    pushf
    push ax
    push cx
    push dx
    push si
.next:
    mov ah,[cs:si]
    inc si
    or ah,ah
    jz .done
    call display_char
    jnc .next
.done:
    pop si
    pop dx
    pop cx
    pop ax
    popf
    ret
boot_attempt:
    pushf
    push ax
    push cx
    push dx
    push si
    call boot_message
    mov ah,[0x0f85]
    add ah,'0'
    call display_char
    jc .done
    mov si,msg_dots
    call boot_message
.done:
    pop si
    pop dx
    pop cx
    pop ax
    popf
    ret
boot_failed:
    push si
    mov si,msg_failed
    call boot_message
    pop si
    ret
msg_banner: db "FM-11 Compatible IPL",13,10,13,10,0
msg_hdd: db "Booting from HDD",0
msg_2hd: db "Booting from 2HD FDD",0
msg_2d: db "Booting from 2D FDD",0
msg_bubble: db "Booting from bubble memory",0
msg_rom: db "Booting from ROM... ",0
msg_dots: db "... ",0
msg_failed: db "Failed",13,10,0
msg_ok: db "OK",13,10,0
msg_no_media: db 13,10,"No bootable media.",13,10,0

; Common 8237 setup, one sector per command.
; IN: DX=DMA address port (10h for 2D,12h for 2HD,14h for HDD)
;     BX=destination offset, CX=sector length (128 or 256)
;     AL=channel (0,1,2)
; OUT: selected channel unmasked, count programmed, terminal latch clear.
; Clobbers AX,DX,SI. Caller restores FDC port after this routine.
dma_read_setup:
    push bp
    mov bp,dx                    ; address port
    mov si,ax                    ; DMA channel number
    mov dx,DMA_MASK
    mov ax,si
    or al,4                     ; mask chosen channel
    out dx,al
    mov dx,DMA_FF
    xor al,al
    out dx,al
    mov dx,bp
    mov ax,bx
    out dx,al
    mov al,ah
    out dx,al
    inc dx                       ; count port
    mov ax,cx
    dec ax
    cmp si,2
    je .count_ready
    ; Floppy boot uses the same 64 KiB count as the legacy read ABI.
    ; The FDC terminates the transfer at the physical sector boundary.
    mov ax,0xffff
.count_ready:
    out dx,al
    mov al,ah
    out dx,al
    mov dx,DMA_BANK
    add dx,si
    xor al,al                    ; DMA bank 0
    out dx,al
    mov dx,DMA_MODE
    mov ax,si
    or al,0x44                  ; single mode + device->memory
    out dx,al
    mov dx,DMA_TC
    in al,dx                     ; clear previous TC latch
    mov dx,DMA_MASK
    mov ax,si                    ; unmask selected channel
    out dx,al
    pop bp
    ret

; FDC Type-I RESTORE, followed by bounded wait.
; IN DX = command/status port (FD18h or FD30h).
; OUT CF=0 when track0 is ready.
fdc_restore:
    mov al,0x0B
    out dx,al
    call fdc_wait_intrq
    jc .error
    in al,dx
    test al,0x90                 ; not ready / seek error
    jnz .error
    clc
    ret
.error:
    stc
    ret

; Wait for INTRQ (bit 6) using PTM T3, not CPU instructions.
; Shared by the initial IPL and the public read/restore/seek API.
; DX is preserved. Check completion before the hardware deadline.
fdc_wait_intrq:
    push dx
    add dx,7
    mov ah,5
    call fdc_timer_arm
.wait:
    in al,dx
    test al,0x40
    jnz .done
    call boot_timer_expired
    jz .wait
    dec ah
    jz .timeout
    call fdc_timer_arm
    jmp short .wait
.timeout:
    pop dx
    mov al,0xd0
    out dx,al
    call fdc_timer_release
    stc
    ret
.done:
    pop dx
    call fdc_timer_release
    clc
    ret

fdc_read_wait:
    call fdc_wait_intrq
    jc .bad
    in al,dx
    or al,al
    jnz .bad
    clc
    ret
.bad:
    stc
    ret

; Selected 2D drive. The ROM does not need a full disk geometry: the IPL
; handles all remaining sectors itself.
boot2d:
    mov dx,0xFD1D
    mov al,[0x0f85]
    or al,0x80
    out dx,al                    ; selected drive / motor
    xor al,al
    mov dx,0xFD1C
    out dx,al                    ; head 0
    mov dx,0xFD18
    call fdc_restore
    jc .error
    mov bp,1                     ; physical sector 1 and 2
    mov bx,BOOT_ADDR
.next:
    mov dx,DMA_ADDR
    xor ax,ax                    ; channel 0
    mov cx,256
    call dma_read_setup
    mov dx,0xFD1A
    mov ax,bp
    out dx,al                    ; sector
    mov dx,0xFD18
    mov al,0x80                  ; READ SECTOR
    out dx,al
    call fdc_read_wait
    mov al,4                     ; mask the selected channel on return
    out DMA_MASK,al
    jc .error
    ; The count is FFFFh minus bytes transferred, not terminal count.
    add bx,256
    inc bp
    cmp bp,3
    jb .next
    clc
    ret
.error:
    stc
    ret

; Selected 2HD drive: start in FM, retry in MFM on a density-related
; read error. Four sectors are loaded at consecutive actual DMA addresses.
boot2hd:
    mov dx,0xFD36
    in al,dx
    mov cl,[0x0f85]
    mov ah,1
    shl ah,cl
    test al,ah
    jz .error
    mov dx,0xFD35
    mov al,[0x0f85]
    out dx,al
    xor al,al
    mov dx,0xFD34
    out dx,al
    mov [0x0fcb],al              ; density of the IPL parameter block
    mov dx,0xFD30
    call fdc_restore
    jc .error
    mov bp,1
    mov bx,BOOT_ADDR
.next:
    mov dx,DMA_ADDR+2
    mov ax,1                     ; channel 1
    mov cx,128                   ; floppy DMA setup uses FFFFh, not CX
    call dma_read_setup
    mov dx,0xFD32
    mov ax,bp
    out dx,al
    mov dx,0xFD30
    mov al,0x80
    out dx,al
    call fdc_wait_intrq
    jc .abort                    ; timeout: do not retry
    in al,dx
    mov ah,al
    mov al,5
    out DMA_MASK,al
    test ah,ah
    jnz .read_error
    ; The masked DMA address points immediately after the data received.
    out DMA_FF,al
    mov dx,DMA_ADDR+2
    in al,dx
    mov ah,al
    in al,dx
    xchg al,ah
    cmp ax,bx
    jbe .error                   ; reject a zero-length or wrapped transfer
    mov bx,ax
    inc bp
    cmp bp,5
    jb .next
    sub bx,BOOT_ADDR
    mov [0x0fc2],bx              ; actual total IPL length
    clc
    ret
.read_error:
    test ah,0x84                 ; not ready / lost data
    jnz .abort
    test ah,0x18                 ; RNF / CRC: try the alternate density
    jz .abort
    cmp byte [0x0fcb],0
    jne .abort
    mov byte [0x0fcb],1
    mov dx,0xfd34
    mov al,0x40
    out dx,al
    jmp .next
.abort:
    mov al,5
    out DMA_MASK,al
.error:
    stc
    ret

; Selected MDC HDD. Binary LBA mode, DMA channel 2.
; Read LBA0 and 1 into contiguous IPL buffer.
boothdd:
    mov al,[0x0f85]
    call hdd_select
    mov dx,0xFDC0
    mov al,0x11                  ; SET CMASK
    out dx,al
    mov dx,0xFDC1
    mov al,[0x0f85]
    and al,1
    or al,0x70                   ; binary LBA addressing + unit
    out dx,al
    xor al,al
    out dx,al
    call hdd_wait
    jc .error
    mov bp,0
    mov bx,BOOT_ADDR
.next:
    mov dx,DMA_ADDR+4
    mov ax,2
    mov cx,256
    call dma_read_setup
    mov al,[0x0f85]
    call hdd_select
    mov dx,0xFDC0
    mov al,0x22                  ; READ
    out dx,al
    mov dx,0xFDC1
    mov al,[0x0f85]
    and al,1
    out dx,al                    ; unit within controller
    xor al,al
    out dx,al                    ; reserved
    out dx,al                    ; LBA[31:24]
    out dx,al                    ; LBA[23:16]
    out dx,al                    ; LBA[15:8]
    mov ax,bp
    out dx,al                    ; LBA[7:0]
    mov al,1
    out dx,al                    ; 0100h transfer bytes
    xor al,al
    out dx,al
    call hdd_wait
    jc .error
    mov dx,DMA_TC
    in al,dx
    test al,4
    jz .error
    add bx,256
    inc bp
    cmp bp,2
    jb .next
    clc
    ret
.error:
    mov al,6
    out DMA_MASK,al
    stc
    ret

; AL = logical HDD unit 0..3; select controller, DMA channel 2.
hdd_select:
    shr al,1
    or al,0x20
    mov dx,0xFDC2
    out dx,al
    ret

; Read 10-byte MDC result and check result[0] bit7.
; CF=0 success; CF=1 hardware error/timeout.
hdd_wait:
    push bx
    push cx
    push dx
    mov dx,0xFDC0
    in al,dx
    test al,0x40
    jnz .ready
    call api_disk_wait_start
.poll:
    in al,dx
    test al,0x40
    jnz .wait_done
    call api_disk_wait_pending
    jnc .poll
    call fdc_timer_release
    stc
    jmp .done
.wait_done:
    call fdc_timer_release
.ready:
    mov dx,0xFDC1
    in al,dx
    mov ah,al
    mov cx,9
.drain:
    in al,dx
    loop .drain
    test ah,0x80
    jnz .fail
    clc
    jmp .done
.fail:
    stc
.done:
    pop dx
    pop cx
    pop bx
    ret

; Far ABI wrappers. Preserve caller AX/DX/DS as the stock disk BIOS
; does; use CF for result. Additional general registers are preserved.
api_restore2d:
    push dx
    mov dx,0xfd1d
    jmp short api_restore
api_restore2hd:
    push dx
    mov dx,0xfd35
api_restore:
    push ax
    push cx
    and al,3
    cmp dx,0xfd1d
    jne .select
    or al,0x80
.select:
    out dx,al
    sub dx,5
    call fdc_restore
    pop cx
    pop ax
    pop dx
    retf

api_read2d:
    push bp
    mov bp,0
    jmp short api_read
api_read2hd:
    push bp
    mov bp,1
api_read:
    push ax
    push bx
    push cx
    push dx
    push si
    push di
    mov di,dx
    mov byte [di+1],0
    ; Select drive and side, then seek if cylinder differs.
    mov dx,0xfd1d
    or bp,bp
    jz .drive
    mov dx,0xfd35
.drive:
    mov al,[di+9]
    and al,3
    or bp,bp
    jnz .select
    or al,0x80
.select:
    out dx,al
    dec dx
    mov al,[di+8]
    and al,1
    or bp,bp
    jz .head
    cmp byte [di+11],0
    je .head
    or al,0x40
.head:
    out dx,al
    sub dx,3
    in al,dx
    cmp al,[di+6]
    je .positioned
    add dx,2
    mov al,[di+6]
    out dx,al
    sub dx,3
    mov al,0x1a
    out dx,al
    call fdc_read_wait_type1
    jnc .seek_ok
    jmp near .error
.seek_ok:
    inc dx
.positioned:
    inc dx
    mov al,[di+7]
    out dx,al
    ; Program a full 64KiB DMA count, as in the stock read service.
    ; Actual bytes transferred are observable in the DMA address/count.
    call api_dma_address
    mov dx,0xfd18
    or bp,bp
    jz .issue
    mov dx,0xfd30
.issue:
    mov al,0x80
    out dx,al
    call fdc_read_wait
    jc .read_error
    mov ax,bp
    or al,4
    out DMA_MASK,al
    clc
    jmp short .return
.read_error:
    ; Map WD status bits to the stock parameter-block error classes.
    mov ah,0x0a
    test al,0x80
    jnz .abort
    mov ah,0x0c
    test al,0x20
    jnz .abort
    mov ah,0x0d
    test al,0x10
    jnz .abort
    mov ah,0x0e
    test al,8
    jnz .abort
    mov ah,0x0f
    test al,4
    jnz .abort
    mov ah,0x10
.abort:
    mov al,0xd0
    out dx,al
    jmp short .store_error
.error:
    mov ah,0x0a
.store_error:
    mov [di+1],ah
    mov ax,bp
    or al,4
    out DMA_MASK,al
    stc
.return:
    pop di
    pop si
    pop dx
    pop cx
    pop bx
    pop ax
    pop bp
    retf

fdc_read_wait_type1:
    call fdc_wait_intrq
    jc .bad
    in al,dx
    test al,0x90
    jnz .bad
    clc
    ret
.bad:
    stc
    ret

; DS:DI parameter block, BP=DMA channel. Use segment:offset, not
; simply the offset in bank zero. BP=2 uses 256-byte HDD records.
api_dma_address:
    mov ax,bp
    or al,4
    out DMA_MASK,al
    xor al,al
    out DMA_FF,al
    mov ax,[di+4]
    mov cl,4
    rol ax,cl
    mov ch,al
    and ch,15
    and al,0xf0
    add ax,[di+2]
    adc ch,0
    mov dx,bp
    shl dx,1
    add dx,DMA_ADDR
    out dx,al
    mov al,ah
    out dx,al
    inc dx
    mov al,0xff
    out dx,al
    cmp bp,2
    jne .count
    xor al,al
.count:
    out dx,al
    mov dx,bp
    add dx,DMA_BANK
    mov al,ch
    out dx,al
    mov ax,bp
    or al,0x44
    out DMA_MODE,al
    in al,DMA_TC
    mov ax,bp
    out DMA_MASK,al
    ret

; Stock FF-terminated console string, DS:DX. Transfer 03h followed
; by 64h chunks (124 bytes max), preserving control sequences across chunks.
api_string:
    push ax
    push bx
    push cx
    push dx
    push si
    push di
    push bp
    mov si,dx
    mov bx,dx
    xor cx,cx
.scan:
    cmp byte [bx],0xff
    je .length
    inc bx
    inc cx
    jnz .scan
    stc
    jmp near .done
.length:
    or cx,cx
    jz .ok
    mov bp,3
.chunk:
    push cx
    call string_acquire
    pop cx
    jc .done
    cmp bp,3
    je .install
    mov dx,0xfc80
    in al,dx
    test al,0x7f
    jnz .sub_error
.install:
    mov di,cx
    mov ah,0
    cmp di,124
    jbe .last
    mov di,124
    mov ah,0x80
.last:
    mov dx,0xfc81
    mov al,ah
    out dx,al
    inc dx
    mov ax,bp
    out dx,al
    inc dx
    mov ax,di
    out dx,al
    inc dx
    sub cx,di
.copy:
    mov al,[si]
    inc si
    out dx,al
    inc dx
    dec di
    jnz .copy
    call string_release
    mov bp,0x64
    or cx,cx
    jnz .chunk
.ok:
    clc
    jmp short .done
.sub_error:
    call string_release
    stc
.done:
    pop bp
    pop di
    pop si
    pop dx
    pop cx
    pop bx
    pop ax
    retf

string_acquire:
    mov dx,0xfd05
    in al,dx
    test al,0x80
    jz .halt
    call api_string_timer_arm
.ready:
    in al,dx
    test al,0x80
    jz .ready_done
    call boot_timer_expired
    jz .ready
    call fdc_timer_release
    stc
    ret
.ready_done:
    call fdc_timer_release
.halt:
    mov al,0x82
    out dx,al
    in al,dx
    test al,0x80
    jnz .ok
    call api_string_timer_arm
.wait:
    in al,dx
    test al,0x80
    jnz .halt_done
    call boot_timer_expired
    jz .wait
    call fdc_timer_release
    mov al,2
    out dx,al
    stc
    ret
.halt_done:
    call fdc_timer_release
.ok:
    clc
    ret
string_release:
    mov dx,0xfc80
    in al,dx
    or al,0x80
    out dx,al
    mov dx,0xfd05
    mov al,2
    out dx,al
    ret

; Bubble read ABI DS:DX -> block: +1 status, +2 offset, +4 segment,
; +6 first page, +8 count. 64-byte pages on 8237 channel 3.
api_bubble_read:
    call bubble_read
    retf
bubble_read:
    push ax
    push bx
    push cx
    push dx
    push si
    mov bx,dx
    mov dx,0xfdd2
    in al,dx
    test al,1
    jnz .early_error
    mov cx,[bx+8]
    jcxz .early_error
    cmp cx,1024
    jbe .valid_count
.early_error:
    jmp near .error
.valid_count:
    mov cl,6
    mov si,[bx+8]
    shl si,cl
    dec si                      ; 8237 count is bytes minus one
    mov ax,[bx+4]
    mov dx,ax
    mov cl,4
    shl ax,cl
    mov cl,12
    shr dx,cl
    add ax,[bx+2]
    adc dx,0
    mov cx,ax
    add cx,si
    jc .error
    and dl,0xf
    push dx
    push ax
    mov dx,0xfdd4
    mov al,[bx+7]
    out dx,al
    inc dx
    mov al,[bx+6]
    out dx,al
    inc dx
    mov al,[bx+9]
    out dx,al
    inc dx
    mov al,[bx+8]
    out dx,al
    mov al,7
    out 0x1a,al
    out 0x1c,al
    pop ax
    out 0x16,al
    mov al,ah
    out 0x16,al
    pop ax
    out 0x23,al
    mov ax,si
    out 0x17,al
    mov al,ah
    out 0x17,al
    mov al,0x47
    out 0x1b,al
    mov al,3
    out 0x1a,al
    mov dx,0xfdd1
    mov al,0xc1
    out dx,al
    inc dx
    in al,dx
    test al,0x80
    jnz .done
    call api_disk_wait_start
.wait:
    in al,dx
    test al,0x80
    jnz .wait_done
    call api_disk_wait_pending
    jnc .wait
    call fdc_timer_release
    mov al,7                    ; mask channel 3 before controller reset
    out DMA_MASK,al
    mov dx,0xfdd1
    mov al,0x0f
    out dx,al
    jmp short .error
.wait_done:
    call fdc_timer_release
.done:
    test al,2
    jnz .error
    mov byte [bx+1],0
    clc
    jmp short .return
.error:
    mov byte [bx+1],0x0a
    stc
.return:
    pop si
    pop dx
    pop cx
    pop bx
    pop ax
    ret
api_bubble_reset:
    push ax
    push dx
    mov dx,0xfdd1
    mov al,0x0f
    out dx,al
    pop dx
    pop ax
    clc
    retf

; Stock HDD service uses CHS: +6 cylinder low, +7 record,
; +8 head, +9 drive; one 256-byte record, units 0..3.
api_hdd_read:
    push ax
    push bx
    push cx
    push dx
    push di
    push bp
    mov di,dx
    mov byte [di+1],0
    cmp byte [di+9],3
    ja .bad
    mov bp,2
    call api_dma_address
    mov al,[di+9]
    call hdd_select
    mov dx,0xfdc0
    mov al,0x11
    out dx,al
    mov dx,0xfdc1
    mov al,[di+9]
    and al,1
    or al,0x60
    out dx,al
    xor al,al
    out dx,al
    call hdd_wait
    jc .bad
    mov dx,0xfdc0
    mov al,0x22
    out dx,al
    mov dx,0xfdc1
    mov al,[di+9]
    and al,1
    out dx,al
    xor al,al
    out dx,al
    out dx,al
    mov al,[di+6]
    out dx,al
    mov al,[di+8]
    out dx,al
    mov al,[di+7]
    out dx,al
    mov al,1
    out dx,al
    xor al,al
    out dx,al
    call hdd_wait
    jc .bad
    mov al,6
    out DMA_MASK,al
    clc
    jmp short .done
.bad:
    mov al,6
    out DMA_MASK,al
    mov byte [di+1],0x0a
    stc
.done:
    pop bp
    pop di
    pop dx
    pop cx
    pop bx
    pop ax
    retf
api_hdd_restore:
    push ax
    push dx
    cmp al,3
    ja .bad
    mov ah,al
    call hdd_select
    mov dx,0xfdc0
    mov al,0x10
    out dx,al
    mov dx,0xfdc1
    mov al,ah
    and al,1
    out dx,al
    xor al,al
    out dx,al
    call hdd_wait
    jmp short .done
.bad:
    stc
.done:
    pop dx
    pop ax
    retf

; Hardware reset execution starts at FFFF0h, not at the beginning of ROM.
times 0xFF0-($-$$) db 0xFF
reset_vector:
    jmp 0xFF00:start
times 0x1000-($-$$) db 0xFF
