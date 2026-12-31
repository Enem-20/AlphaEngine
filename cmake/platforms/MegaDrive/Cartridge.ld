OUTPUT_ARCH(m68k)
ENTRY(_start)
MEMORY {
    ROM (rx) : ORIGIN = 0, LENGTH = 4M
    RAM (rw) : ORIGIN = 0xff0000, LENGTH = 64K
}
__stack = 0xfffffc;
SECTIONS {
    .vectors 0 : { KEEP(*(.vectors)) } > ROM
    ASSERT(SIZEOF(.vectors) == 0x100, "Expected the 64 MC68000 vectors")
    /* AlphaCartridge fills the header between the vectors and the entry point. */
    .text 0x200 : { KEEP(*(.text.boot)) *(.text .text.*) *(.rodata .rodata.*) . = ALIGN(4); } > ROM
    .init_array : { KEEP(*(.init_array* .ctors* .fini_array* .dtors*)) } > ROM
    ASSERT(SIZEOF(.init_array) == 0, "Use constant initialization for cartridge globals")
    .data : {
        __data_begin = .;
        *(.data .data.*)
        __data_end = .;
    } > RAM AT> ROM
    __data_load = LOADADDR(.data);
    .bss (NOLOAD) : {
        __bss_begin = .;
        *(.bss .bss.* COMMON)
        __bss_end = .;
    } > RAM
    ASSERT(__bss_end <= __stack - 4096, "Not enough space for the cartridge stack")
    /DISCARD/ : { *(.comment .note* .eh_frame*) }
}
