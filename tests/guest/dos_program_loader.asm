; SPDX-License-Identifier: GPL-2.0-or-later
; A boot sector that runs one .COM program on the bare machine, for tests that
; need the PC but no MS-DOS (tests/msdos_images.py, program_disk). The program
; begins in sector 3 of the floppy and may take 16 sectors. Of INT 21h it has
; 25h, 35h and 4Ch, which shows "EXIT " with the code in hexadecimal and waits.
bits 16
org 0x7c00
    cli
    xor ax, ax
    mov ds, ax
    mov ss, ax
    mov sp, 0x7c00
    mov word [0x21 * 4], dos
    mov [0x21 * 4 + 2], ax
    sti
    mov ax, 0x1000
    mov es, ax
    mov ax, 0x0210
    mov bx, 0x100
    mov cx, 3
    xor dx, dx
    int 0x13
    mov ax, 0x1000
    mov ds, ax
    cli
    mov ss, ax
    mov sp, 0xfffe
    sti
    jmp 0x1000:0x100

dos:
    cmp ah, 0x4c
    je exit
    push ds
    push si
    push ax
    xor si, si
    mov ds, si
    xor ah, ah
    shl ax, 2
    mov si, ax
    pop ax
    cmp ah, 0x35
    je .get
    pop bx                      ; 25h: the vector is DS:DX of the caller
    pop cx
    push cx
    push bx
    mov [si], dx
    mov [si + 2], cx
    jmp .end
.get:
    les bx, [si]
.end:
    pop si
    pop ds
    iret

exit:
    sti
    xor cx, cx
    mov ds, cx
    mov bl, al
    mov si, text
.char:
    lodsb
    or al, al
    jz .code
    call show
    jmp .char
.code:
    mov al, bl
    shr al, 4
    call digit
    mov al, bl
    and al, 15
    call digit
.wait:
    hlt
    jmp .wait
digit:
    add al, '0'
    cmp al, '9'
    jbe show
    add al, 'A' - '9' - 1
show:
    push bx
    mov ah, 0x0e
    mov bx, 7
    int 0x10
    pop bx
    ret
text: db 13, 10, 'EXIT ', 0
    times 510 - ($ - $$) db 0
    dw 0xaa55
