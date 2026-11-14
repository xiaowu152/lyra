; stage2.asm - load a bzImage and an initrd without a bootloader framework.
;
; GRUB costs 138 KB of core.img plus an ext2 partition to hold the kernel.
; This does the same job in 1.1 KB.
;
; The hard part is that the BIOS can only DMA below 1 MB, while the kernel is
; 1.3 MB and has to end up at 0x100000.  So it is read in 32 KB chunks into a
; fixed low buffer, and each chunk is hoisted with an unreal-mode segment.
;
; This code lives at 8000:0000 (linear 0x80000), not at 7C00:0000 like a
; normal boot sector.  The 0x8000 paragraph is where SeaBIOS keeps the
; scratch copies it restores the IVT from; a loader that parks its own GDT
; and variables there gets them silently overwritten mid-transfer, and the
; next store lands on top of the interrupt table.
;
; Memory layout:
;   0x10000          scratch, 32 KB read buffer
;   0x80000          this loader
;   0x90000          setup half of the kernel (16 KB), plus boot_params
;   0x98000          command line
;   0x100000         compressed kernel  (= hdr.code32_start)
;   0x4000000        initrd            (clear of the 0x1000000 decompression
;                                      zone that hdr.init_size describes)
        org     0x0000
        bits    16

LSEG             equ 0x8000
KERNEL_LBA      equ 9
BUF_SEG         equ 0x1000              ; 0x10000, 32 KB of scratch
CHUNK           equ 64                  ; sectors per read (32 KB)
INITRD_ADDR     equ 0x04000000

start:
        cli
        mov     ax, LSEG
        mov     ds, ax
        xor     ax, ax
        mov     es, ax
        mov     ss, ax
        mov     sp, 0x7C00
        sti
        mov     [drive], dl

        call    init_serial
        mov     al, 'A'
        call    putc

        call    enable_a20
        mov     al, 'B'
        call    putc

; ---- geometry: never assume 18 sectors and two heads ------------------
        mov     ah, 0x08
        mov     dl, [drive]
        push    ds
        int     0x13
        pop     ds
        jc      fail
        and     cl, 0x3F                ; CL bits 0-5: sectors per track
        mov     [spt], cl
        movzx   ax, dh
        inc     ax                      ; DH: highest head index
        mov     [heads], al
        mov     al, [spt]
        mul     byte [heads]
        mov     [spc], ax               ; sectors per cylinder

; ---- first chunk: the setup header lives at offset 0x1F1 --------------
        mov     dword [lba], KERNEL_LBA
        mov     dword [lba+4], 0
        mov     dword [dst], 0x10000
        mov     ecx, CHUNK
        call    load_stream
        mov     al, '1'
        call    putc

        mov     ax, BUF_SEG
        mov     es, ax
        cmp     word [es:0x01FE], 0xAA55
        jne     fail
        cmp     dword [es:0x0202], 0x53726448   ; "HdrS"
        jne     fail

        mov     al, [es:0x01F1]                 ; setup_sects
        test    al, al
        jnz     .have_sects
        mov     al, 4
.have_sects:
        inc     al
        movzx   eax, al
        mov     [ssects], eax
        shl     eax, 9
        mov     [setup_bytes], eax
        mov     eax, [es:0x0214]                ; hdr.code32_start
        mov     [k32], eax
        mov     al, '2'
        call    putc

; ---- setup half -> 0x90000 -------------------------------------------
        mov     cx, [setup_bytes]               ; <= 33 sectors, fits a word
        mov     ax, BUF_SEG
        mov     ds, ax
        mov     ax, 0x9000
        mov     es, ax
        xor     si, si
        xor     di, di
        cld
        rep     movsb
        mov     ax, LSEG
        mov     ds, ax
        mov     al, '3'
        call    putc

; ---- compressed half -> code32_start, chunk by chunk ------------------
        mov     eax, [ssects]
        add     eax, KERNEL_LBA
        mov     [lba], eax
        mov     dword [lba+4], 0
        mov     ecx, [kern_sectors]
        sub     ecx, [ssects]
        mov     eax, [k32]
        mov     [dst], eax
        call    load_stream
        mov     al, '4'
        call    putc

; ---- initrd -> INITRD_ADDR, chunk by chunk ----------------------------
        mov     eax, [initrd_lba]
        mov     [lba], eax
        mov     dword [lba+4], 0
        mov     ecx, [initrd_sectors]
        mov     dword [dst], INITRD_ADDR
        call    load_stream
        mov     al, '5'
        call    putc

; ---- command line at 0x98000 -----------------------------------------
        mov     si, cmdline
        mov     cx, cmdline_len
        mov     ax, 0x9800
        mov     es, ax
        xor     di, di
        cld
        rep     movsb

; ---- patch the boot_params header now sitting at 0x90000 -------------
        mov     ax, 0x9000
        mov     es, ax
        mov     byte  [es:0x0210], 0xFF         ; hdr.type_of_loader: without
        mov     word  [es:0x01FA], 0x0318       ; this the kernel ignores the
                                                ; initrd entirely
        mov     dword [es:0x0228], 0x00098000   ; hdr.cmd_line_ptr
        mov     dword [es:0x0218], INITRD_ADDR  ; hdr.ramdisk_image
        mov     eax, [initrd_bytes]
        mov     [es:0x021C], eax                ; hdr.ramdisk_size
        mov     al, '6'
        call    putc

        mov     dl, [drive]
        mov     ax, 0x9000              ; the setup reads DS as its own
        mov     ds, ax                  ; segment in its very first
        xor     ax, ax                  ; instruction, so it has to point
        mov     es, ax                  ; at 0x90000 before the jump
        jmp     0x9000:0x0200

; ----------------------------------------------------------------------
; load_stream: read ECX sectors starting at [lba] into [dst], CHUNK at a
; time, through a 32 KB buffer at 0x10000, one CHS sector per BIOS call.
load_stream:
        mov     [remain], ecx
        test    ecx, ecx
        jz      .done
.loop:
        mov     ebx, [remain]           ; EBX is clobbered by INT 13h (BX is
        test    ebx, ebx                ; the transfer buffer), so keep the
        jz      .done                   ; countdown in memory instead
        mov     eax, CHUNK
        cmp     ebx, eax
        jae     .full
        mov     eax, ebx
.full:
        mov     [chunk], ax
        mov     word [cur], 0
.rd:
        mov     ax, [cur]
        cmp     ax, [chunk]
        jae     .rd_done

        mov     eax, [lba]
        movzx   edx, word [cur]         ; [cur] is a word: reading four
        add     eax, edx                ; bytes here pulls in cyl/head/sect
        xor     edx, edx
        movzx   ecx, word [spc]
        div     ecx
        mov     [cyl], al
        mov     eax, edx
        xor     edx, edx
        movzx   ecx, byte [spt]
        div     ecx
        mov     [head], al
        inc     dl
        mov     [sect], dl

        mov     ah, 0x02
        mov     al, 1
        mov     ch, [cyl]
        mov     cl, [sect]
        mov     dh, [head]
        mov     dl, [drive]
        mov     bx, [cur]
        shl     bx, 9
        push    ds
        push    es
        mov     es, word [bufseg]
        int     0x13
        pop     es
        pop     ds
        jc      fail
        inc     word [cur]
        jmp     .rd
.rd_done:

        movzx   eax, word [chunk]
        sub     [remain], eax
        add     [lba], eax
        adc     dword [lba+4], 0

        mov     ecx, eax                ; chunk size in sectors : EAX
        shl     ecx, 9
        add     ecx, 3
        shr     ecx, 2
        mov     edx, [dst]              ; read dst while DS still addresses
        call    enter_unreal            ; this segment
        mov     esi, 0x10000
        mov     edi, edx
        cld
        a32 rep movsd                   ; a32: 32-bit ESI/EDI, or the 16-bit
        call    leave_unreal            ; address size wraps at 64 KB
        mov     ax, LSEG
        mov     ds, ax
        mov     [dst], edi
        jmp     .loop
.done:
        ret

; ----------------------------------------------------------------------
enter_unreal:
        cli
        lgdt    [gdt_desc]
        mov     eax, cr0
        or      al, 1
        mov     cr0, eax
        jmp     short .pm
.pm:
        mov     ax, 0x10
        mov     ds, ax
        mov     es, ax
        mov     fs, ax
        mov     gs, ax
        mov     eax, cr0
        and     al, 0xFE
        mov     cr0, eax
        jmp     short .rm
.rm:
        sti
        ret

leave_unreal:
        push    0
        pop     ds
        push    0
        pop     es
        push    0
        pop     fs
        push    0
        pop     gs
        ret

; ----------------------------------------------------------------------
; A20.  If it stays shut, the copy to 0x4000000 silently wraps to 0 and
; eats the interrupt vector table, this loader included.
enable_a20:
        mov     ax, 0x2401              ; ask the BIOS first
        int     0x15

        in      al, 0x92                ; fast A20
        or      al, 2
        and     al, 0xFE                ; bit 0 = fast reset, never set it
        out     0x92, al

        call    .kbc                    ; and the keyboard controller
        call    .kbc

        call    enter_unreal            ; verify: 1 MB must not alias 0
        mov     ebx, 0x100000           ; a 32-bit base forces an a32 prefix;
        mov     byte [ebx], 0x5A        ; a bare [0x100000] is truncated
        cmp     byte [ebx], 0x5A
        jne     .dead
        push    ds
        xor     ax, ax
        mov     ds, ax
        mov     al, [0x0000]
        pop     ds
        cmp     al, 0x5A
        je      .dead
        call    leave_unreal
        mov     ax, LSEG
        mov     ds, ax
        ret
.dead:
        mov     al, 'X'
        call    putc
        cli
        hlt
        jmp     .dead

.kbc:
        call    .w1
        mov     al, 0xAD                ; disable keyboard
        out     0x64, al
        call    .w1
        mov     al, 0xD0                ; read output port
        out     0x64, al
        call    .w2
        in      al, 0x60
        push    ax
        call    .w1
        mov     al, 0xD1                ; write output port
        out     0x64, al
        call    .w1
        pop     ax
        or      al, 2
        out     0x60, al
        call    .w1
        mov     al, 0xAE                ; enable keyboard
        out     0x64, al
        call    .w1
        ret
.w1:    in      al, 0x64
        test    al, 2
        jnz     .w1
        ret
.w2:    in      al, 0x64
        test    al, 1
        jz      .w2
        ret

; ----------------------------------------------------------------------
init_serial:
        mov     dx, 0x3F9
        xor     al, al
        out     dx, al                  ; no interrupts
        mov     dx, 0x3FB
        mov     al, 0x80
        out     dx, al                  ; DLAB
        mov     dx, 0x3F8
        mov     al, 1                   ; 115200
        out     dx, al
        mov     dx, 0x3F9
        xor     al, al
        out     dx, al
        mov     dx, 0x3FB
        mov     al, 3                   ; 8N1
        out     dx, al
        mov     dx, 0x3FA
        mov     al, 0xC7
        out     dx, al                  ; fifo on
        mov     dx, 0x3FC
        mov     al, 3
        out     dx, al                  ; DTR | RTS
        ret

putc:                                   ; AL = character
        push    ax
        push    cx
        push    dx
        mov     ah, al
        mov     dx, 0x3FD
        mov     cx, 0x4000
.wait:  in      al, dx
        test    al, 0x20
        jnz     .send
        loop    .wait
.send:  mov     dx, 0x3F8
        mov     al, ah
        out     dx, al
        pop     dx
        pop     cx
        pop     ax
        ret

; ----------------------------------------------------------------------
fail:
        mov     ax, LSEG
        mov     ds, ax
        mov     [err], ah
        mov     si, msg
.next:
        lodsb
        or      al, al
        jz      .hex
        mov     ah, 0x0E
        mov     bx, 0x0007
        int     0x10
        jmp     .next
.hex:
        mov     bl, [err]
        mov     al, bl
        shr     al, 4
        call    .nib
        mov     al, bl
        and     al, 0x0F
        call    .nib
        mov     si, nl
.print:
        lodsb
        or      al, al
        jz      .hang
        mov     ah, 0x0E
        mov     bx, 0x0007
        int     0x10
        jmp     .print
.nib:
        add     al, '0'
        cmp     al, '9'
        jbe     .out
        add     al, 7
.out:
        mov     ah, 0x0E
        mov     bx, 0x0007
        int     0x10
        ret
.hang:
        mov     al, '!'
        call    putc
        cli
        hlt
        jmp     .hang

; ---- data ------------------------------------------------------------
        align   8
gdt:
        dq      0
        dq      0x00CF9A000000FFFF      ; 32-bit code
        dq      0x00CF92000000FFFF      ; 32-bit data, 4 GB
gdt_end:
gdt_desc:
        dw      gdt_end - gdt - 1
        dd      LSEG * 16 + gdt

        align   4
drive:  db      0
err:    db      0
cur:            dw 0
cyl:            db 0
head:           db 0
sect:           db 0
bufseg:         dw BUF_SEG
spt:            db 18
heads:          db 2
spc:            dw 36
chunk:          dw 0
setup_bytes:    dd 0
ssects:         dd 0
k32:            dd 0
lba:            dq 0
dst:            dd 0
remain:         dd 0
kern_sectors:   dd 0xDEADBEEF           ; patched by the build
initrd_sectors: dd 0xDEADBEE1
initrd_lba:     dd 0xDEADBEE0
initrd_bytes:   dd 0xDEADBEE2

cmdline:
        db      "vga=0x318 quiet loglevel=3"
        db      0
cmdline_end:
cmdline_len equ cmdline_end - cmdline

msg:    db      "Lweios: boot failed, code "
nl:     db      13, 10, 0
