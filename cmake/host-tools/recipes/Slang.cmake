include_guard(GLOBAL)
include("${CMAKE_CURRENT_LIST_DIR}/../../toolchains/sources/Portable.cmake")

function(alpha_build_slang out cache work cc cxx jobs)
    set(src "${cache}/slang-2026.24")
    alpha_portable_checkout("${src}" shader-slang/slang 4c3000c47108bcea6aa0a1bbb2e55118c70d845a)
    execute_process(COMMAND git -C "${src}" submodule update --init --depth=1 --jobs=3 --
        external/miniz external/lz4 external/unordered_dense external/vulkan external/lua
        external/cmark external/fast_float external/spirv-headers external/nlohmann-json external/glm
        COMMAND_ERROR_IS_FATAL ANY)
    set(options -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_POLICY_VERSION_MINIMUM=3.5
        -DSLANG_VERSION_FULL=2026.24 -DSLANG_VERSION_NUMERIC=2026.24 -DSLANG_INSTALL_USER_SKILLS=OFF
        -DSLANG_ENABLE_CUDA=OFF -DSLANG_ENABLE_OPTIX=OFF -DSLANG_ENABLE_NVAPI=OFF
        -DSLANG_ENABLE_SLANG_RHI=OFF -DSLANG_ENABLE_SLANG_GLSLANG=OFF
        -DSLANG_ENABLE_TESTS=OFF -DSLANG_ENABLE_EXAMPLES=OFF -DSLANG_ENABLE_GFX=OFF
        -DSLANG_ENABLE_SLANGD=OFF -DSLANG_ENABLE_SLANGI=OFF -DSLANG_ENABLE_SLANGRT=OFF
        -DSLANG_ENABLE_REPLAYER=OFF -DSLANG_ENABLE_DXIL=OFF -DSLANG_EXCLUDE_TINT=ON -DSLANG_WEBGPU_DAWN_BINARY_URL=
        -DSLANG_SLANG_LLVM_FLAVOR=DISABLE -DSLANG_ENABLE_SLANG_PROXY=OFF)
    set(build "${work}/slang-build")
    set(prefix "${work}/slang-install")
    if(ALPHA_HOST_CROSS_WINDOWS)
        set(native "${work}/generators")
        execute_process(COMMAND "${CMAKE_COMMAND}" -S "${src}" -B "${native}" ${options}
            "-DCMAKE_C_COMPILER=${ALPHA_GENERATOR_ROOT}/bin/gcc"
            "-DCMAKE_CXX_COMPILER=${ALPHA_GENERATOR_ROOT}/bin/g++" COMMAND_ERROR_IS_FATAL ANY)
        execute_process(COMMAND "${CMAKE_COMMAND}" --build "${native}" --target all-generators
            --parallel "${jobs}" COMMAND_ERROR_IS_FATAL ANY)
        # MinGW can enter the record layer before its global mutex is initialized.
        list(APPEND options -DCMAKE_SYSTEM_NAME=Windows -DCMAKE_SYSTEM_PROCESSOR=x86_64
            -DSLANG_ENABLE_RECORD_REPLAY=OFF
            -DCMAKE_EXE_LINKER_FLAGS=-static -DCMAKE_EXE_LINKER_FLAGS_RELEASE=-municode
            -DCMAKE_MODULE_LINKER_FLAGS=-static
            -DCMAKE_SHARED_LINKER_FLAGS=-static "-DSLANG_GENERATORS_PATH=${native}/generators/Release/bin")
    else()
        list(APPEND options "-DCMAKE_BUILD_RPATH_USE_ORIGIN=ON")
    endif()
    execute_process(COMMAND "${CMAKE_COMMAND}" -S "${src}" -B "${build}" ${options}
        "-DCMAKE_C_COMPILER=${cc}" "-DCMAKE_CXX_COMPILER=${cxx}" COMMAND_ERROR_IS_FATAL ANY)
    execute_process(COMMAND "${CMAKE_COMMAND}" --build "${build}" --target slangc slang-glsl-module
        --parallel "${jobs}" COMMAND_ERROR_IS_FATAL ANY)
    set(base "${build}/Release")
    file(GLOB bins "${base}/bin/slangc" "${base}/bin/slangc.exe" "${base}/bin/*slang*.dll")
    file(COPY ${bins} DESTINATION "${prefix}/bin")
    file(GLOB libs "${base}/lib/libslang*.so*")
    foreach(file IN LISTS libs)
        get_filename_component(name "${file}" NAME)
        file(MAKE_DIRECTORY "${prefix}/lib")
        file(COPY_FILE "${file}" "${prefix}/lib/${name}")
    endforeach()
    file(COPY "${src}/LICENSE" "${src}/LICENSES" DESTINATION "${prefix}")
    file(MAKE_DIRECTORY "${prefix}/third-party-notices")
    file(COPY_FILE "${src}/LICENSE" "${prefix}/third-party-notices/Slang-source-LICENSE")
    alpha_resolve_host_tool(slang slangc ROOT "${prefix}")
    set(${out} "${slang}" PARENT_SCOPE)
endfunction()
