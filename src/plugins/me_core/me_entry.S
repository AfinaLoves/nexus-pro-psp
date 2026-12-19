.set noreorder
.section .text.entry,"ax",@progbits
.global _start
_start:
    jal me_worker_main
    nop
1:  b 1b
    nop
