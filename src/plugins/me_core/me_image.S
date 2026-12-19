.section .rodata,"a",@progbits
.balign 64
.global me_image_start, me_image_end
me_image_start:
.incbin "src/plugins/me_core/me_worker.bin"
me_image_end:
