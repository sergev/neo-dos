; SPDX-License-Identifier: GPL-2.0-or-later
; A program with paging that rebuilds the TLB without end and reads the BIOS
; data through it, as programs that map EMS pages all the time do under EMM386
; (tools/test_dos_frame_hook.py). It ends with code 42.
bits 16
org 0x100
%define TURNS 6000000
%define DIRECTORY 0x40000
%define TABLE 0x41000
    cld
    mov ax, DIRECTORY >> 4      ; the first 4 MB, one to one
    mov es, ax
    xor di, di
    xor eax, eax
    mov ecx, 1024
    rep stosd
    mov dword [es:0], TABLE | 3
    mov di, TABLE - DIRECTORY
    mov eax, 3
    mov cx, 1024
.page:
    stosd
    add eax, 4096
    loop .page
    cli
    lgdt [table]
    mov eax, cr0
    or al, 1
    mov cr0, eax
    jmp dword 8:(0x10000 + protected)

bits 32
protected:
    mov ax, 16
    mov ds, ax
    mov eax, DIRECTORY
    mov cr3, eax
    mov eax, cr0
    or eax, 0x80000000
    mov cr0, eax
    jmp .next
.next:
    mov ecx, TURNS
.turn:
    mov eax, cr3
    mov cr3, eax
    mov al, [0x418]
    dec ecx
    jnz .turn
    mov eax, cr0
    and eax, 0x7fffffff
    mov cr0, eax
    xor eax, eax
    mov cr3, eax
    jmp 24:back

bits 16
back:
    mov ax, 32
    mov ds, ax
    mov eax, cr0
    and al, 0xfe
    mov cr0, eax
    jmp 0x1000:real
real:
    mov ax, 0x1000
    mov ds, ax
    sti
    mov ax, 0x4c2a
    int 0x21

align 8
gdt: dq 0
    dq 0x00cf9a000000ffff       ; 8: code, 4 GB
    dq 0x00cf92000000ffff       ; 16: data, 4 GB
    dq 0x00009a010000ffff       ; 24: code of 16 bits at 10000h
    dq 0x000092010000ffff       ; 32: data of 16 bits there
table: dw table - gdt - 1
    dd 0x10000 + gdt
