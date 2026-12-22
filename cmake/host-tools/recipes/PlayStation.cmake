include_guard(GLOBAL)
include("${CMAKE_CURRENT_LIST_DIR}/../../toolchains/sources/Portable.cmake")

function(alpha_ps1_checkout dir)
    alpha_portable_checkout("${dir}" Lameguy64/PSn00bSDK 06e65bea3a778b2dae5af77a7935ae3868ddd4d3)
endfunction()

function(alpha_portable_ps1_tools root build downloads suffix jobs)
    set(ps "${downloads}/PSn00bSDK")
    alpha_ps1_checkout("${ps}")
    # Neither elf2x nor mkpsxiso needs the optional FLAC decoder in dumpsxiso.
    execute_process(COMMAND git -C "${ps}" submodule update --init --depth=1 -- tools/tinyxml2 tools/mkpsxiso
        COMMAND_ERROR_IS_FATAL ANY)
    execute_process(COMMAND git -C "${ps}/tools/mkpsxiso" submodule update --init --depth=1 --jobs=3
        -- tinyxml2 ThreadPool ghc miniaudio COMMAND_ERROR_IS_FATAL ANY)
    foreach(tool IN ITEMS elf2x mkpsxiso)
        set(src "${ps}/tools")
        if(tool STREQUAL "mkpsxiso")
            string(APPEND src "/mkpsxiso")
        endif()
        set(dir "${build}/${tool}")
        execute_process(COMMAND "${CMAKE_COMMAND}" -G Ninja -S "${src}" -B "${dir}"
            ${ARGN} -DMKPSXISO_NO_LIBFLAC=ON -DCMAKE_CXX_FLAGS=-include\ cstdint
            "-DCMAKE_RUNTIME_OUTPUT_DIRECTORY=${dir}/bin" COMMAND_ERROR_IS_FATAL ANY)
        execute_process(COMMAND "${CMAKE_COMMAND}" --build "${dir}" --parallel "${jobs}" --target "${tool}"
            COMMAND_ERROR_IS_FATAL ANY)
        file(COPY "${dir}/bin/${tool}${suffix}" DESTINATION "${root}/bin")
    endforeach()
    foreach(component IN ITEMS . tools/mkpsxiso tools/mkpsxiso/miniaudio tools/mkpsxiso/ghc
            tools/mkpsxiso/ThreadPool tools/mkpsxiso/tinyxml2)
        file(GLOB notices LIST_DIRECTORIES FALSE "${ps}/${component}/LICENSE*" "${ps}/${component}/COPYING*")
        file(COPY ${notices} DESTINATION "${root}/third-party-notices/PSn00bSDK/${component}")
    endforeach()
endfunction()

function(alpha_portable_ps1_sdk ps gcc build root jobs)
    foreach(config IN ITEMS Debug Release)
        set(dir "${build}/${config}")
        execute_process(COMMAND "${CMAKE_COMMAND}" -G Ninja -S "${ps}/libpsn00b" -B "${dir}"
            "-DPSN00BSDK_TC=${gcc}" -DPSN00BSDK_VERSION=0.24 -DCMAKE_C_STANDARD=17 "-DCMAKE_BUILD_TYPE=${config}"
            "-DCMAKE_INSTALL_PREFIX=${root}" COMMAND_ERROR_IS_FATAL ANY)
        execute_process(COMMAND "${CMAKE_COMMAND}" --build "${dir}" --parallel "${jobs}" --target install
            COMMAND_ERROR_IS_FATAL ANY)
    endforeach()
    file(GLOB notices "${ps}/LICENSE*" "${ps}/README*")
    file(COPY ${notices} DESTINATION "${root}")
endfunction()
