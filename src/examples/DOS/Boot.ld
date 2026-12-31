OUTPUT_FORMAT(binary)
SECTIONS
{
    . = 0x7c00;
    .boot : { *(.boot) }
    . = 0x7c00 + 510;
    .signature : { SHORT(0xaa55) }
    .game : { *(.data) }
    ASSERT(SIZEOF(.game) <= 17 * 512, "Test image exceeds the first floppy track")
    . = 0x7c00 + 1440 * 1024 - 1;
    .padding : { BYTE(0) }
    /DISCARD/ : { *(*) }
}
