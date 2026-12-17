set(alpha_scalar_options "")
foreach(lang IN ITEMS C CXX)
    list(APPEND alpha_scalar_options
        "$<$<COMPILE_LANG_AND_ID:${lang},GNU>:-fno-tree-vectorize>"
        "$<$<COMPILE_LANG_AND_ID:${lang},Clang,AppleClang>:-fno-vectorize>"
        "$<$<COMPILE_LANG_AND_ID:${lang},Clang,AppleClang>:-fno-slp-vectorize>"
        "$<$<COMPILE_LANG_AND_ID:${lang},MSVC>:/Qvec->")
endforeach()

set(alpha_cpu "${CMAKE_SYSTEM_PROCESSOR}")
if(CMAKE_CXX_COMPILER_TARGET)
    string(REGEX REPLACE "-.*" "" alpha_cpu "${CMAKE_CXX_COMPILER_TARGET}")
elseif(CMAKE_CXX_COMPILER_ARCHITECTURE_ID)
    set(alpha_cpu "${CMAKE_CXX_COMPILER_ARCHITECTURE_ID}")
elseif(CMAKE_OSX_ARCHITECTURES)
    set(alpha_cpu "${CMAKE_OSX_ARCHITECTURES}")
endif()
string(TOLOWER "${alpha_cpu}" alpha_cpu)
if(alpha_cpu MATCHES "^(x86_64|amd64|x64|x86|i[3-6]86)$")
    if(CMAKE_SIZEOF_VOID_P EQUAL 8)
        set(alpha_x86_options "-march=x86-64;-mno-sse3;-mno-avx")
    else()
        set(alpha_x86_options "-mno-mmx;-mno-sse;-mno-sse2;-mno-avx")
        list(APPEND alpha_scalar_options "$<$<COMPILE_LANG_AND_ID:CXX,MSVC>:/arch:IA32>"
            "$<$<COMPILE_LANG_AND_ID:C,MSVC>:/arch:IA32>")
    endif()
    foreach(lang IN ITEMS C CXX)
        foreach(flag IN LISTS alpha_x86_options)
            list(APPEND alpha_scalar_options
                "$<$<COMPILE_LANG_AND_ID:${lang},GNU,Clang,AppleClang>:${flag}>")
        endforeach()
    endforeach()
endif()

add_compile_options(${alpha_scalar_options})
add_compile_definitions(ALPHA_DISABLE_SIMD=1)
target_compile_options(AlphaSDK INTERFACE ${alpha_scalar_options})
target_compile_definitions(AlphaSDK INTERFACE ALPHA_DISABLE_SIMD=1)
message(STATUS "AlphaEngine SIMD disabled, target CPU: ${alpha_cpu}")
