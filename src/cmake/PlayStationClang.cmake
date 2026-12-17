if(ps1_root)
    set(ALPHA_PS1_ROOT "${ps1_root}")
elseif(NOT ALPHA_PS1_ROOT)
    set(ALPHA_PS1_ROOT "${PSN00BSDK_TC}")
endif()
include("${ALPHA_PS1_ROOT}/lib/libpsn00b/cmake/sdk.cmake")
set(alpha_ps1_gxx "${CMAKE_CXX_COMPILER}")
find_program(ALPHA_PS1_CLANG NAMES clang++-23 clang++)
if(NOT ALPHA_PS1_CLANG)
    message(FATAL_ERROR "Install Clang with the MIPS target and C++26 support, set ALPHA_PS1_CLANG to clang++, or use -DALPHA_PS1_CXX26=OFF for SDK GCC.")
endif()

set(CMAKE_CXX_COMPILER "${ALPHA_PS1_CLANG}")
set(CMAKE_CXX_COMPILER_TARGET mipsel-none-elf)
set(CMAKE_PROJECT_INCLUDE "${CMAKE_CURRENT_LIST_DIR}/scripts/PlayStationCompiler.cmake")
list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES ALPHA_PS1_ROOT ALPHA_PS1_CLANG)

get_property(alpha_ps1_probe GLOBAL PROPERTY IN_TRY_COMPILE)
if(NOT alpha_ps1_probe AND NOT alpha_ps1_checked)
    set(alpha_ps1_checked ON)
    set(probe "${CMAKE_BINARY_DIR}/CMakeFiles/alpha_mips")
    file(CONFIGURE OUTPUT "${probe}.cpp" CONTENT
        "static_assert(__cplusplus > 202302L);\nint check(int* p) { return *p + p[1]; }\n")
    execute_process(COMMAND "${ALPHA_PS1_CLANG}" --target=mipsel-none-elf -march=mips1 -msoft-float
        -mno-abicalls -fno-pic -G0 -std=gnu++26 -ffreestanding -fno-use-init-array
        -fno-c++-static-destructors -O2 -c "${probe}.cpp" -o "${probe}.o"
        RESULT_VARIABLE compiled ERROR_VARIABLE diagnostic)
    if(NOT compiled EQUAL 0)
        message(FATAL_ERROR "PS1 needs clang++ with MIPS-I and -std=gnu++26. Set ALPHA_PS1_CLANG or use -DALPHA_PS1_CXX26=OFF.\n${diagnostic}")
    endif()
endif()
