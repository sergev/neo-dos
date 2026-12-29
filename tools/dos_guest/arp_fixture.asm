; SPDX-License-Identifier: GPL-2.0-or-later
; A boot sector for tools/test_msdos_network.py: sets up the NE2000 at 300h
; as its data sheet says, asks who has 10.0.2.2 and prints the hardware
; address of the answer. Polls; no interrupt.
        cpu 386
        org 7c00h
BASE    equ 300h
%macro reg 2                    ; register, value
        mov dx,BASE+%1
        mov al,%2
        out dx,al
%endmacro
        xor ax,ax
        mov ds,ax
        mov es,ax
        mov ss,ax
        mov sp,7c00h
        cld
        reg 0,21h               ; stop, page 0
        reg 0eh,49h             ; words, normal operation
        reg 0ah,0
        reg 0bh,0
        reg 0ch,4               ; take broadcasts
        reg 0dh,0
        reg 1,46h               ; the receive ring: pages 46h to 7Fh
        reg 3,46h
        reg 2,80h
        reg 7,0ffh
        reg 0fh,0
        reg 0,61h               ; page 1: the address, the current page
        mov si,arp+6
        mov dx,BASE+1
        mov cx,6
.mac:   lodsb
        out dx,al
        inc dx
        loop .mac
        reg 7,46h
        reg 0,22h               ; start
        reg 8,0                 ; the frame goes to page 40h
        reg 9,40h
        reg 0ah,60
        reg 0bh,0
        reg 0,12h
        mov dx,BASE+10h
        mov si,arp
        mov cx,30
        rep outsw
        reg 4,40h
        reg 5,60
        reg 6,0
        reg 0,26h               ; send
.wait:  mov dx,BASE+7
        in al,dx
        test al,1               ; received
        jz .wait
        reg 8,0                 ; the frame and its header of four bytes
        reg 9,46h
        reg 0ah,64
        reg 0bh,0
        reg 0,0ah
        mov dx,BASE+10h
        mov di,7e00h
        mov cx,32
        rep insw
        cmp dword [7e00h+4+12],01000608h ; ARP of Ethernet
        jne .bad
        cmp byte [7e00h+4+21],2 ; an answer
        jne .bad
        mov si,answer
        call print
        mov si,7e00h+4+22
        mov cx,6
.hex:   lodsb
        push ax
        shr al,4
        call digit
        pop ax
        call digit
        loop .hex
.stop:  jmp .stop
.bad:   mov si,wrong
        call print
        jmp .stop
digit:  and al,15
        add al,'0'
        cmp al,'9'
        jbe out
        add al,7
        jmp out
print:  lodsb
        or al,al
        jz .end
        call out
        jmp print
.end:   ret
out:    mov ah,0eh
        mov bx,7
        int 10h
        ret
answer: db 'ARP ANSWER ',0
wrong:  db 'WRONG FRAME',0
arp:    db 0ffh,0ffh,0ffh,0ffh,0ffh,0ffh, 52h,54h,0,12h,34h,56h, 8,6
        db 0,1, 8,0, 6, 4, 0,1, 52h,54h,0,12h,34h,56h, 10,0,2,15
        db 0,0,0,0,0,0, 10,0,2,2
        times 60-($-arp) db 0
        times 510-($-$$) db 0
        dw 0aa55h
