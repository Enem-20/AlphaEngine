OUTPUT_FORMAT(elf32-i386)
ENTRY(alphaDosEntry)
SECTIONS
{
    . = 0x100;
    .text : { KEEP(*(.start)) *(.text*) }
    .rodata : { *(.rodata*) }
    .data : { *(.data*) }
    .init_array : { KEEP(*(.init_array*)) }
    .bss (NOLOAD) : { __bss_start = .; *(.bss*) *(COMMON) __bss_end = .; }
    /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) }
    ASSERT(SIZEOF(.init_array) == 0, "DOS games require constant global initialization")
    ASSERT(__bss_end <= 0xe000, "DOS game exceeds 64 KiB including PSP and 8 KiB stack")
}
