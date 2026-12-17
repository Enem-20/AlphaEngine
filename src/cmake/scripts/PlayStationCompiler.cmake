get_property(alpha_ps1_probe GLOBAL PROPERTY IN_TRY_COMPILE)
if(alpha_ps1_probe)
    return()
endif()
include("${ALPHA_PS1_ROOT}/lib/libpsn00b/cmake/internal_setup.cmake")
set(CMAKE_CXX_STANDARD 26)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
string(REPLACE "<CMAKE_CXX_COMPILER>" "\"${alpha_ps1_gxx}\"" CMAKE_CXX_LINK_EXECUTABLE "${CMAKE_CXX_LINK_EXECUTABLE}")
string(REPLACE "<LINK_LIBRARIES>" "-Wl,--start-group <LINK_LIBRARIES> -Wl,--end-group"
    CMAKE_CXX_LINK_EXECUTABLE "${CMAKE_CXX_LINK_EXECUTABLE}")
list(APPEND CMAKE_CXX_COMPILE_OBJECT "\"${CMAKE_OBJCOPY}\" --remove-section=.note.GNU-stack <OBJECT>")

execute_process(COMMAND "${alpha_ps1_gxx}" -dumpfullversion OUTPUT_VARIABLE alpha_ps1_gcc_version
    OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
set(alpha_ps1_cxx_include "${PSN00BSDK_TC}/mipsel-none-elf/include/c++/${alpha_ps1_gcc_version}")
if(NOT EXISTS "${alpha_ps1_cxx_include}/type_traits")
    message(FATAL_ERROR "Missing MIPS C++ headers at ${alpha_ps1_cxx_include}. Check PSN00BSDK_TC.")
endif()
file(CONFIGURE OUTPUT "${PROJECT_BINARY_DIR}/ps1_entry.hpp" CONTENT "extern \"C\" int main();\n")
get_target_property(alpha_ps1_sdk_options psn00bsdk INTERFACE_COMPILE_OPTIONS)
set(alpha_ps1_clang_options
    -march=mips1 -mabi=32 -msoft-float -mno-abicalls -fno-pic -G0 -nostdinc++
    -fno-builtin -ffreestanding -fdata-sections -ffunction-sections -fsigned-char
    -fno-exceptions -fno-rtti -fno-use-init-array -fno-c++-static-destructors
    -fno-unwind-tables -fno-threadsafe-statics
    -fno-strict-overflow -include "${PROJECT_BINARY_DIR}/ps1_entry.hpp")
set_property(TARGET psn00bsdk PROPERTY INTERFACE_COMPILE_OPTIONS
    "$<$<NOT:$<COMPILE_LANGUAGE:CXX>>:${alpha_ps1_sdk_options}>"
    "$<$<COMPILE_LANGUAGE:CXX>:${alpha_ps1_clang_options}>")
target_include_directories(psn00bsdk SYSTEM INTERFACE
    "$<$<COMPILE_LANGUAGE:CXX>:${PSN00BSDK_INCLUDE};${alpha_ps1_cxx_include};${alpha_ps1_cxx_include}/mipsel-none-elf/soft-float>")
