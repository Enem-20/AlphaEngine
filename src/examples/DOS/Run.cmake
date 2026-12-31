cmake_minimum_required(VERSION 3.28)
execute_process(COMMAND "${QEMU}" -cpu pentium -machine pc -accel tcg -display none -serial none
    -monitor none -no-reboot -boot a
    -drive "file=${DISK},format=raw,if=floppy,readonly=on" -device isa-debug-exit,iobase=0xf4,iosize=0x04
    RESULT_VARIABLE result TIMEOUT 12)
# isa-debug-exit returns (value << 1) | 1; 0x10 signals success.
if(NOT result STREQUAL "33")
    message(FATAL_ERROR "Pixel Relay DOS boot, VGA or keyboard test failed: ${result}")
endif()
