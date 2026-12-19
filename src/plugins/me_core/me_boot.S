.text
.set noreorder
.balign 16
.global nexus_me_boot, nexus_me_boot_end
nexus_me_boot:
    mtc0 $zero, $28
    mtc0 $zero, $29
    li $k1, 16384
1:  addiu $k1, $k1, -64
    cache 0x01, 0($k1)
    cache 0x00, 0($k1)
    bnez $k1, 1b
    nop
    mtc0 $zero, $13
    mtc0 $zero, $12
    nop
    nop
    lui $t0, 0xBCC0
    li $t1, -1
    sw $t1, 0($t0)
    li $t1, 1
    sw $t1, 0x30($t0)
    sw $t1, 0x40($t0)
    lui $k0, 0xBFC0
    lw $sp, 0x604($k0)
    lw $a0, 0x608($k0)
    lw $t0, 0x60C($k0)
    lw $t1, 0x610($k0)
    lui $t2, 0xA001
2:  lbu $t3, 0($t0)
    sb $t3, 0($t2)
    addiu $t0, $t0, 1
    addiu $t2, $t2, 1
    addiu $t1, $t1, -1
    bnez $t1, 2b
    nop
    sync
    lw $t9, 0x600($k0)
    jr $t9
    nop
nexus_me_boot_end:
