; SPDX-License-Identifier: GPL-2.0-or-later
; NEOSHARE.COM: a folder of the host as a drive of MS-DOS.
;
;       NEOSHARE [drive:]       the drive letter, H: without one
;
; A resident program of MS-DOS that runs on the machine of Neo98. DOS asks
; whoever answers INT 2Fh AH=11h (the network redirector interface) for
; every file of a drive that is none of its own. This program hands each
; call, registers and all, to the host through a routine in the BIOS of the
; machine (tools/dosbox_pure_share.inc), which does the work.
; Long file names (INT 21h AH=71h) do not exist on the drive. The driver
; DOSLFN answers those calls for every drive and finds nothing on one that is
; no FAT disk, so this program, loaded after it, says "not supported" first:
; COMMAND.COM then asks again for the 8.3 name.
; It also halts the processor while DOS or a program does nothing but wait for
; a key, so that a machine at its prompt does not keep the host busy; that
; works without a folder too.
;
; Build: nasm -f bin neoshare.asm -o neoshare.com  (tools/test_msdos_share.py
; compares the result with the neoshare.com beside this file)
        cpu 386
        org 100h
        jmp start

old2f   dd 0
old28   dd 0
old21   dd 0
host    dd 0                    ; the routine of the host
shared  db 0                    ; 1: the drive is there
drive   db 0

int2f:  cmp ah,11h
        je .redirector
        cmp ax,1680h            ; a program gives its time away
        je .idle
.chain: jmp far [cs:old2f]
.redirector:
        cmp byte [cs:shared],0
        je .chain
        ; The host changes the registers and the carry flag of the caller.
        ; For a call that is not about its drive it adds one to the return
        ; address, and the next instruction is the jump behind the IRET.
        call far [cs:host]
        iret
        jmp far [cs:old2f]
.idle:  call idle
        mov al,0
        iret

int28:  call idle               ; DOS waits for a key
        jmp far [cs:old28]

; Programs also call these two between pieces of their work, as SCANDISK does.
; The host knows how much ran since the last call, and halts only a loop.
idle:   push ax
        mov ax,4e01h
        call far [cs:host]
        cmp al,1
        pop ax
        jne .work
        sti
        hlt
.work:  ret

int21:  cmp ah,71h
        jne .chain
        cmp byte [cs:shared],0
        je .chain
        push bx
        push ax
        mov bx,dx               ; most functions have the name at DS:DX
        cmp al,60h              ; TRUENAME and open have it at DS:SI
        je .source
        cmp al,6ch
        jne .kind
.source:
        mov bx,si
        jmp .name
.kind:  cmp al,47h              ; the current folder of drive DL, 0 this one
        je .number
        cmp al,4fh              ; these have a handle or no drive
        je .other
        cmp al,0a0h
        ja .other
.name:  mov ah,[bx]
        cmp byte [bx+1],':'
        jne .current
        and ah,0dfh
        sub ah,'A'
        jmp .compare
.number:
        mov ah,dl
        dec ah
        jns .compare
.current:
        mov ah,19h
        pushf
        call far [cs:old21]
        mov ah,al
.compare:
        cmp ah,[cs:drive]
        jne .other
        pop ax
        pop bx
        mov ax,7100h
        push bp
        mov bp,sp
        or byte [bp+6],1        ; carry
        pop bp
        iret
.other: pop ax
        pop bx
.chain: jmp far [cs:old21]
resident:

start:  mov dx,no_host
        mov ax,0f000h
        mov es,ax
        xor di,di
.search:
        mov si,signature
        mov cx,4
        push di
        repe cmpsw
        pop di
        je .found
        add di,16
        jnz .search
        jmp fail
.found: mov eax,[es:di+8]
        mov [host],eax

        mov al,'H'              ; the letter of the command line
        mov si,81h
.next:  mov bl,[si]
        inc si
        cmp bl,' '
        je .next
        cmp bl,9
        je .next
        cmp bl,13
        je .letter
        mov al,bl
        and al,0dfh
        mov dx,usage
        cmp al,'A'
        jb fail
        cmp al,'Z'
        ja fail
        cmp byte [si],':'
        jne fail
.letter:
        mov [text.letter],al
        sub al,'A'
        mov [drive],al

        mov ax,1168h            ; a function DOS does not have: are we here?
        mov bx,4e39h
        int 2fh
        mov dx,twice
        cmp bx,394eh
        je fail

        mov ah,52h              ; the list of lists
        int 21h
        push es
        push bx
        mov ax,5d06h            ; the swappable data area
        int 21h
        pop di
        pop es                  ; ES:DI list of lists, DS:SI data area
        mov dl,[cs:drive]
        mov ax,4e00h
        call far [cs:host]
        push cs
        pop ds
        mov dx,no_drive
        cmp al,2
        je fail
        mov dx,no_folder
        cmp al,0
        jne .message            ; without a folder: idle calls only
        mov byte [shared],1
        mov dx,text
.message:
        mov ah,9
        int 21h

        mov ax,352fh
        int 21h
        mov [old2f],bx
        mov [old2f+2],es
        mov ax,3528h
        int 21h
        mov [old28],bx
        mov [old28+2],es
        mov ax,3521h
        int 21h
        mov [old21],bx
        mov [old21+2],es
        mov dx,int21
        mov ax,2521h
        int 21h
        mov dx,int2f
        mov ax,252fh
        int 21h
        mov dx,int28
        mov ax,2528h
        int 21h
        mov es,[2ch]            ; the environment is not needed any more
        mov ah,49h
        int 21h
        mov dx,(resident-$$+100h+15)/16
        mov ax,3100h
        int 21h

fail:   push cs
        pop ds
        mov ah,9
        int 21h
        mov ax,4c01h
        int 21h

signature db 'NEO98DOS'
text:   db 'NEOSHARE: drive '
.letter db 'H: is the shared folder of the host.',13,10,'$'
no_folder db 'NEOSHARE: no shared folder; saves the power of the host.',13,10,'$'
no_host db 'NEOSHARE needs the machine of Neo98.',13,10,'$'
no_drive db 'NEOSHARE: this drive letter is in use, or above LASTDRIVE.',13,10,'$'
twice   db 'NEOSHARE is loaded already.',13,10,'$'
usage   db 'NEOSHARE [drive:]',13,10
        db 'Makes the shared folder of the host a drive, H: without a letter.',13,10,'$'
