.section .crt0,"ax",%progbits
.global _start
_start:
    b entry
    .word mod0 - _start
    .ascii "HOMEBREW"
entry:
    cbnz x0, stop
    mov w0, w1
    bl run
stop:
    svc #7
    b stop
mod0:
    .ascii "MOD0"
    .word _DYNAMIC - mod0
    .word __bss_start__ - mod0
    .word __bss_end__ - mod0
    .word __eh_frame_hdr_start - mod0
    .word __eh_frame_hdr_end - mod0
    .word 0
