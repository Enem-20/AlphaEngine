alpha_register_platform(NAME Windows SYSTEM Windows ENTRY DESKTOP RUNTIME HOSTED ARCHITECTURES x86_64 x86 aarch64 armv7 PROVIDERS GCC LLVM MSVC ARTIFACTS EXE DLL GROUPS desktop)

alpha_register_target(PLATFORM Windows ARCH x86_64 TRIPLE x86_64-w64-mingw32 ABI mingw-ucrt-win32 PROVIDER GCC PRESET windows)
