// DOS loads a COM image at CS:0100. GCC -m16 uses 32-bit stack operands,
// so discard the unknown upper half of ESP before entering C++.
extern "C" [[gnu::naked, gnu::section(".start")]] void alphaDosEntry() {
    asm volatile(
        "movzwl %sp, %esp\n"
        "andl $-16, %esp\n"
        "cld\n"
        "movl $__bss_start, %edi\n"
        "movl $__bss_end, %ecx\n"
        "subl %edi, %ecx\n"
        "xorl %eax, %eax\n"
        "addr32 rep stosb\n"
        "calll main\n"
        "movb $0x4c, %ah\n"
        "int $0x21\n");
}
