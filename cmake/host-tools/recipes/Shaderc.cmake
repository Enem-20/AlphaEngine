include_guard(GLOBAL)
include("${CMAKE_CURRENT_LIST_DIR}/../Source.cmake")

function(alpha_shaderc_checkout git dir repo commit)
    set(sparse)
    if(repo STREQUAL "KhronosGroup/glslang")
        set(sparse "/*" "!/Test/")
    elseif(repo STREQUAL "KhronosGroup/SPIRV-Tools")
        set(sparse "/*" "!/test/*" "/test/CMakeLists.txt" "!/source/fuzz/*" "/source/fuzz/CMakeLists.txt")
    endif()
    message(STATUS "Fetching ${repo} at ${commit}")
    execute_process(COMMAND "${git}" -C "${dir}" fetch --depth 1 "https://github.com/${repo}.git" "${commit}" COMMAND_ERROR_IS_FATAL ANY)
    if(sparse)
        execute_process(COMMAND "${git}" -C "${dir}" sparse-checkout set --no-cone ${sparse} RESULT_VARIABLE result)
        if(NOT result STREQUAL "0")
            message(STATUS "Sparse checkout unavailable for ${repo}, using full checkout")
        endif()
    endif()
    execute_process(COMMAND "${git}" -C "${dir}" checkout --detach "${commit}" COMMAND_ERROR_IS_FATAL ANY)
endfunction()

function(alpha_prepare_shaderc root source_cache abi cc cxx jobs)
    find_program(git NAMES git NO_CMAKE_FIND_ROOT_PATH NO_CACHE REQUIRED)
    set(revision 0968768c61d4eb7dd861114412e904bb3d59b7b6)
    set(source "${source_cache}/shaderc-2025.1")
    file(MAKE_DIRECTORY "${source_cache}")
    message(STATUS "Checking Shaderc and SPIR-V sources in ${source}")
    file(LOCK "${source}.lock" GUARD FUNCTION TIMEOUT 3600)
    # With SHADERC_SKIP_TESTS only these three dependencies are required.
    set(entries
        ".|google/shaderc|${revision}"
        "third_party/glslang|KhronosGroup/glslang|8b822ee8ac2c3e52926820f46ad858532a895951"
        "third_party/spirv-headers|KhronosGroup/SPIRV-Headers|54a521dd130ae1b2f38fef79b09515702d135bdd"
        "third_party/spirv-tools|KhronosGroup/SPIRV-Tools|f289d047f49fb60488301ec62bafab85573668cc")
    foreach(entry IN LISTS entries)
        string(REPLACE "|" ";" fields "${entry}")
        list(GET fields 0 relative)
        list(GET fields 1 repo)
        list(GET fields 2 commit)
        set(dir "${source}/${relative}")
        if(NOT EXISTS "${dir}/.git")
            file(MAKE_DIRECTORY "${dir}")
            execute_process(COMMAND "${git}" init "${dir}" COMMAND_ERROR_IS_FATAL ANY)
        endif()
        # A failed fetch leaves an initialized repository without HEAD.
        execute_process(COMMAND "${git}" -C "${dir}" rev-parse --verify --quiet HEAD
            RESULT_VARIABLE missing OUTPUT_VARIABLE actual OUTPUT_STRIP_TRAILING_WHITESPACE)
        if(missing)
            alpha_shaderc_checkout("${git}" "${dir}" "${repo}" "${commit}")
            execute_process(COMMAND "${git}" -C "${dir}" rev-parse HEAD OUTPUT_VARIABLE actual OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
        endif()
        execute_process(COMMAND "${git}" -C "${dir}" status --porcelain --untracked-files=no OUTPUT_VARIABLE dirty OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
        if(NOT actual STREQUAL commit OR dirty)
            message(FATAL_ERROR "Unexpected revision or tracked modifications: ${dir}")
        endif()
    endforeach()
    string(SHA256 identity "${entries}")
    include("${CMAKE_CURRENT_FUNCTION_LIST_DIR}/ShaderTables.cmake")
    message(STATUS "Preparing Shaderc sources and SPIR-V tables")
    alpha_shader_tables("${source}" "${identity}" prepared identity)
    set(exe "")
    if(CMAKE_HOST_WIN32 OR ALPHA_HOST_CROSS_WINDOWS)
        set(exe .exe)
    endif()
    foreach(tool IN ITEMS glslc spirv-val spirv-opt spirv-dis glslangValidator)
        alpha_register_host_tool(NAME "${tool}" EXECUTABLE "${tool}" VERSION_ARGS --version VERSION_REGEX ".+")
    endforeach()
    alpha_acquire_host_source(result glslc CACHE_ROOT "${root}/host-cache" SOURCE_DIR "${prepared}"
        SOURCE_ID "git:${identity}" VERSION 2025.1 ABI "${abi}" HOST_CC "${cc}" HOST_CXX "${cxx}" JOBS "${jobs}"
        CMAKE_ARGS -DSHADERC_SKIP_TESTS=ON -DSHADERC_SKIP_EXAMPLES=ON -DSHADERC_SKIP_COPYRIGHT_CHECK=ON
            -DSPIRV_SKIP_TESTS=ON -DSPIRV_SKIP_EXECUTABLES=OFF -DGLSLANG_TESTS=OFF -DENABLE_GLSLANG_BINARIES=ON
        TARGETS glslc_exe spirv-val spirv-opt spirv-dis glslang-standalone
        ARTIFACTS "glslc/glslc${exe}=glslc${exe}"
            "third_party/spirv-tools/tools/spirv-val${exe}=spirv-val${exe}"
            "third_party/spirv-tools/tools/spirv-opt${exe}=spirv-opt${exe}"
            "third_party/spirv-tools/tools/spirv-dis${exe}=spirv-dis${exe}"
            "third_party/glslang/StandAlone/glslang${exe}=glslangValidator${exe}"
        VALIDATE_TOOLS spirv-val spirv-opt spirv-dis glslangValidator)
    # Preserve upstream notices alongside the redistributed executables.
    file(MAKE_DIRECTORY "${root}/third-party-notices")
    foreach(entry IN LISTS entries)
        string(REPLACE "|" ";" fields "${entry}")
        list(GET fields 0 relative)
        list(GET fields 1 repo)
        string(REPLACE "/" "-" label "${repo}")
        file(GLOB notices LIST_DIRECTORIES false
            "${source}/${relative}/LICENSE*" "${source}/${relative}/COPYING*"
            "${source}/${relative}/NOTICE*")
        foreach(notice IN LISTS notices)
            get_filename_component(filename "${notice}" NAME)
            file(COPY_FILE "${notice}" "${root}/third-party-notices/shader-host-${label}-${filename}" ONLY_IF_DIFFERENT)
        endforeach()
    endforeach()
    get_filename_component(bin "${result}" DIRECTORY)
    file(MAKE_DIRECTORY "${root}/bin")
    foreach(tool IN ITEMS glslc spirv-val spirv-opt spirv-dis glslangValidator)
        file(COPY "${bin}/${tool}${exe}" DESTINATION "${root}/bin")
    endforeach()
endfunction()
