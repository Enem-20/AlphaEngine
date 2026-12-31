.section .vectors,"a"
.long __stack
.long _start
.rept 62
.long fault
.endr
.section .text.boot,"ax"
.global _start
_start:
    move.w #0x2700,%sr
    move.b 0xa10001,%d0
    andi.b #15,%d0
    beq.s init
    move.l #0x53454741,0xa14000
init:
    move.w #0x100,0xa11100
    move.w #0,0xa11200
    lea __data_load,%a0
    lea __data_begin,%a1
    lea __data_end,%a2
    bra.s 2f
1:  move.b (%a0)+,(%a1)+
2:  cmpa.l %a2,%a1
    bcs.s 1b
    lea __bss_begin,%a1
    lea __bss_end,%a2
    bra.s 4f
3:  clr.b (%a1)+
4:  cmpa.l %a2,%a1
    bcs.s 3b
    jsr alphaMain
fault:
    stop #0x2700
    bra.s fault
