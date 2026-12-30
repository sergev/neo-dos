; SPDX-License-Identifier: GPL-2.0-or-later
; The times of a search with long names (INT 21h AX=714Eh and 714Fh), for
; tools/test_msdos_share.py: writes the time of the last change, 8 bytes, of
; TIME1.TXT and TIME2.TXT in the current folder, first asked for with SI=0,
; then with SI=1.
bits 16
org 0x100

        xor si, si
        call search
        mov si, 1
        call search
        mov ax, 0x4c00
        int 0x21

search: mov ax, 0x714e
        mov cx, 0x20
        mov dx, mask
        mov di, found
        int 0x21
        mov [handle], ax
        call write
        mov ax, 0x714f
        mov bx, [handle]
        mov di, found
        int 0x21
        call write
        mov ax, 0x71a1
        mov bx, [handle]
        int 0x21
        ret

write:  mov ah, 0x40
        mov bx, 1
        mov cx, 8
        mov dx, found + 0x14
        int 0x21
        ret

mask:   db 'TIME?.TXT', 0
handle: dw 0
found:  times 0x13e db 0
