// Real-mode BIOS test harness. Load the COM at 1000:0100, queue a reset,
// movement and exit, and provide just the DOS exit interrupt used by the game.
extern "C" [[gnu::naked, gnu::section(".boot")]] void biosStart() {
    asm volatile(
        "cli\n"
        "xorw %ax, %ax\n"
        "movw %ax, %ss\n"
        "movl $0x7c00, %esp\n"
        "movw %ax, %ds\n"
        "sti\n"
        "movw $0x1000, %ax\n"
        "movw %ax, %es\n"
        "movw $0x100, %bx\n"
        "movw $2, %cx\n"
        "xorb %dh, %dh\n"
        "movw $0x0211, %ax\n"   // Sectors 2 through 18 on the first track.
        "int $0x13\n"
        "jc failed\n"
        "movw $0x3920, %cx\n"
        "movb $5, %ah\n"
        "int $0x16\n"
        "movw $0x4d00, %cx\n"
        "movb $5, %ah\n"
        "int $0x16\n"
        "movw $0x011b, %cx\n"
        "movb $5, %ah\n"
        "int $0x16\n"
        "cli\n"
        "movl 0x40, %eax\n"
        "movl %eax, oldVideo\n"
        "movl $video, 0x40\n"
        "movl $exited, 0x84\n"
        "movw $0x1000, %ax\n"
        "movw %ax, %ds\n"
        "movw %ax, %es\n"
        "movw %ax, %ss\n"
        "movl $0xfffe, %esp\n"
        "sti\n"
        "ljmp $0x1000, $0x0100\n"

        // Check actual VGA memory before restoring the text display.
        "video:\n"
        "cmpw $3, %ax\n"
        "jne 1f\n"
        "pushw %es\n"
        "pushw $0xa000\n"
        "popw %es\n"
        "cmpb $11, %es:96*320+29\n"  // Right edge of the player after Right.
        "jne failed\n"
        "cmpb $4, %es:24*320+60\n"   // Exactly one patrol tick after Space.
        "jne failed\n"
        "cmpb $10, %es:78*320+304\n" // Gate.
        "jne failed\n"
        "cmpb $14, %es:3*320+6\n"    // First pixel of the score.
        "jne failed\n"
        "popw %es\n"
        "movb $1, %cs:drawn\n"
        "1: ljmp *%cs:oldVideo\n"

        "exited:\n"
        "cmpw $0x4c00, %ax\n"
        "jne failed\n"
        "cmpb $1, %cs:drawn\n"
        "jne failed\n"
        "movb $0x10, %al\n"
        "jmp 2f\n"
        "failed: movb $0x11, %al\n"
        "2: outb %al, $0xf4\n"
        "cli\n"
        "hlt\n"
        "oldVideo: .long 0\n"
        "drawn: .byte 0\n");
}
