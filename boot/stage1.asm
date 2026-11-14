; stage1.asm - 512-byte MBR for the record branch.
;
; Reads eight sectors of stage2 from LBA 1 to 8000:0000 and jumps there.
; stage2 is deliberately not loaded at 7C00: a loader longer than 1 KB runs
; straight into the paragraph SeaBIOS uses for scratch, and gets shredded.
; No partition table is needed: the whole image is one flat address space
; and stage2 never asks the BIOS for a filesystem.
        org     0x7C00
        bits    16

start:
        cli
        xor     ax, ax
        mov     ds, ax
        mov     es, ax
        mov     ss, ax
        mov     sp, 0x7C00
        sti
        mov     [drive], dl

        mov     ah, 0x02
        mov     al, 8
        mov     ch, 0
        mov     cl, 2
        mov     dh, 0
        mov     dl, [drive]
        mov     bx, 0x8000
        mov     es, bx
        xor     bx, bx
        int     0x13
        jc      fail
        jmp     0x8000:0x0000

fail:
        mov     si, msg
.next:
        lodsb
        or      al, al
        jz      hang
        mov     ah, 0x0E
        mov     bx, 0x0007
        int     0x10
        jmp     .next
hang:
        hlt
        jmp     hang

        align   4
dap:
        db      0x10
        db      0
        dw      8               ; sectors
        dw      0x7E00          ; offset
        dw      0               ; segment
        dq      1               ; LBA
drive:  db      0
msg:    db      "Lweios: boot read failed", 13, 10, 0

        times   446 - ($ - $$) db 0
; One partition entry covering the image.  It is never read by stage2, but
; SeaBIOS is happier about a disk that has a bootable partition than one
; that does not.
        db      0x80
        db      0x00, 0x02, 0x00
        db      0x83
        db      0xFE, 0xFF, 0xFF
        dd      1
        dd      2879
        times   48 db 0
        dw      0xAA55
