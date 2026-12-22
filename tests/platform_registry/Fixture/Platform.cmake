# Two paths to a shared parent, plus one group declared only by the platform.
alpha_register_group(NAME fixture-devices GROUPS consoles)
alpha_register_group(NAME fixture-local GROUPS fixture-devices)
alpha_register_group(NAME fixture-mobile GROUPS fixture-devices)
alpha_register_platform(NAME Fixture SYSTEM Generic ENTRY CUSTOM RUNTIME FREESTANDING
    ARCHITECTURES x86_64 aarch64 PROVIDERS GCC ARTIFACTS ELF
    GROUPS fixture-local fixture-mobile fixture-preview)
foreach(arch IN ITEMS x86_64 aarch64)
    alpha_register_target(PLATFORM Fixture ARCH "${arch}" TRIPLE "${arch}-none-elf"
        ABI elf PROVIDER GCC PRESET fixture)
endforeach()
