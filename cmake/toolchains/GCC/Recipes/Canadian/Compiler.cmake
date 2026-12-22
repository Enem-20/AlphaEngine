include_guard(GLOBAL)

# Windows Git often checks shell scripts out with CRLF. Export the submodule
# index with LF into a private build tree without changing the user's checkout.
function(alpha_windows_checkout_source source stage)
    if(EXISTS "${stage}" OR NOT EXISTS "${source}/.git")
        message(FATAL_ERROR "Expected an initialized submodule and a new output directory: ${source} -> ${stage}")
    endif()
    find_program(git_tool NAMES git NO_CMAKE_FIND_ROOT_PATH NO_CACHE REQUIRED)
    execute_process(COMMAND "${git_tool}" -C "${source}" diff --cached --quiet HEAD --
        COMMAND_ERROR_IS_FATAL ANY)
    file(MAKE_DIRECTORY "${stage}")
    execute_process(COMMAND "${git_tool}" -C "${source}"
        -c core.autocrlf=false -c core.eol=lf -c core.longpaths=true
        checkout-index --all "--prefix=${stage}/"
        COMMAND_ERROR_IS_FATAL ANY)
endfunction()

function(alpha_canadian_patch_gcc out source work patch)
    set(tree "${work}/source")
    if(NOT EXISTS "${tree}")
        cmake_path(IS_PREFIX source "${tree}" NORMALIZE nested)
        if(nested)
            message(FATAL_ERROR "GCC build directory must be outside its source tree")
        endif()

        string(RANDOM LENGTH 12 token)
        set(stage "${work}/source-${token}")
        if((CMAKE_HOST_WIN32 OR CMAKE_HOST_SYSTEM_NAME STREQUAL "MSYS")
                AND EXISTS "${source}/.git")
            alpha_windows_checkout_source("${source}" "${stage}")
            find_program(git_tool NAMES git NO_CMAKE_FIND_ROOT_PATH NO_CACHE REQUIRED)
            # Limit repository discovery to the export. The parent directory
            # may itself be inside AlphaEngine's Git working tree.
            execute_process(COMMAND "${CMAKE_COMMAND}" -E env "GIT_CEILING_DIRECTORIES=${work}"
                "${git_tool}" -C "${stage}" -c core.autocrlf=false apply "${patch}"
                COMMAND_ERROR_IS_FATAL ANY)
        else()
            find_program(patch_tool NAMES patch REQUIRED)
            file(COPY "${source}/" DESTINATION "${stage}" PATTERN ".git" EXCLUDE)
            execute_process(COMMAND "${patch_tool}" --batch --forward --fuzz=0 -p1 -i "${patch}"
                WORKING_DIRECTORY "${stage}" COMMAND_ERROR_IS_FATAL ANY)
        endif()
        file(RENAME "${stage}" "${tree}")
    endif()

    file(SHA256 "${tree}/gcc/real.h" real)
    file(SHA256 "${tree}/gcc/data-streamer.cc" streamer)
    if(NOT real STREQUAL "1b5ca816a7e570e7335746fac5567e0d1dd139611668f5d5ab26e3a2a9e6464c"
       OR NOT streamer STREQUAL "dd5f1d8235683bf67a6348865174d2ac82d61297f653a5db597474a0d815df82")
        message(FATAL_ERROR "Patched GCC sources changed in ${tree}")
    endif()
    set(${out} "${tree}" PARENT_SCOPE)
endfunction()

function(alpha_canadian_build_compiler)
    cmake_parse_arguments(
        PARSE_ARGV 0 G
        ""
        "BUILD;HOST;TARGET;VERSION;SOURCE;SOURCE_ID;PREFIX;WORK;JOBS;HOST_DEPS;TARGET_TOOLS;SYSROOT;THREADS"
        "ENVIRONMENT"
    )

    if(G_UNPARSED_ARGUMENTS OR G_KEYWORDS_MISSING_VALUES)
        message(FATAL_ERROR "Invalid Canadian GCC request")
    endif()

    foreach(field IN ITEMS
        BUILD HOST TARGET VERSION SOURCE SOURCE_ID
        PREFIX WORK JOBS HOST_DEPS TARGET_TOOLS THREADS
    )
        if(NOT G_${field})
            message(FATAL_ERROR "Missing Canadian GCC field: ${field}")
        endif()
    endforeach()

    if(NOT G_JOBS MATCHES "^[1-9][0-9]*$")
        message(FATAL_ERROR "Invalid GCC job count")
    endif()

    file(READ "${G_SOURCE}/gcc/BASE-VER" source_version)
    string(STRIP "${source_version}" source_version)

    if(NOT source_version VERSION_EQUAL G_VERSION)
        message(FATAL_ERROR
            "GCC source version mismatch: ${source_version}")
    endif()

    find_program(shell NAMES bash REQUIRED)
    find_program(make_tool NAMES gmake make REQUIRED)

    set(args
        "--build=${G_BUILD}"
        "--host=${G_HOST}"
        "--target=${G_TARGET}"
        "--prefix=${G_PREFIX}"
        "--with-gmp=${G_HOST_DEPS}"
        "--with-mpfr=${G_HOST_DEPS}"
        "--with-mpc=${G_HOST_DEPS}"
        "--with-build-time-tools=${G_TARGET_TOOLS}/${G_TARGET}/bin"
        --with-gnu-as
        --with-gnu-ld
        --enable-checking=release
        --disable-bootstrap
        --disable-multilib
        --disable-werror
        --disable-nls
        --disable-libcc1
        --disable-analyzer
        --without-isl
    )

    if(ALPHA_CANADIAN_LTO)

        foreach(file IN ITEMS
            include/zstd.h
            lib/libzstd.a
        )
            if(NOT EXISTS "${G_HOST_DEPS}/${file}")
                message(FATAL_ERROR
                    "Missing Windows HOST Zstd: ${file}")
            endif()
        endforeach()

        list(APPEND args
            --enable-languages=c,c++,lto
            --enable-lto
            --disable-plugin
            --enable-linker-plugin
            "--with-zstd=${G_HOST_DEPS}"
        )

    else()

        list(APPEND args
            --enable-languages=c,c++
            --disable-lto
            --disable-plugin
            --without-zstd
        )

    endif()

    if(G_TARGET STREQUAL "mipsel-none-elf")
        list(APPEND args
            --without-headers
            --with-newlib
            --with-arch=r3000
            --with-tune=r3000
            --with-abi=32
            --with-float=soft
            --disable-shared
            --disable-threads
            --disable-libssp
            --disable-libquadmath
            --disable-libatomic
            --disable-libgomp
            --disable-libsanitizer
            --disable-libstdcxx
            --disable-fixincludes
        )

    elseif(G_TARGET MATCHES "-linux-gnu$")
        if(NOT IS_DIRECTORY "${G_SYSROOT}/usr/include")
            message(FATAL_ERROR "Missing Linux target sysroot")
        endif()

        if(G_BUILD STREQUAL G_HOST)
            # Ordinary MSYS2 cross build. The associated runtime is built
            # with xgcc below instead of being imported from a Linux host.
            list(APPEND args --disable-libsanitizer --disable-libgomp --disable-libquadmath
                --disable-libitm --disable-libvtv --disable-fixincludes --disable-win32-registry)
        endif()
        list(APPEND args
            "--with-sysroot=${G_SYSROOT}"
            "--with-build-sysroot=${G_SYSROOT}"
            "--enable-threads=${G_THREADS}"
            --enable-multiarch
            --enable-shared
        )

    elseif(G_TARGET MATCHES "-mingw32$")
        list(APPEND args
            "--enable-threads=${G_THREADS}"
            --enable-shared
            --disable-fixincludes
            --disable-win32-registry
            --with-default-msvcrt=ucrt
        )

        if(NOT G_HOST STREQUAL G_TARGET)
            list(APPEND args
                "--with-sysroot=${G_SYSROOT}")
        endif()

    else()
        message(FATAL_ERROR
            "Unsupported Canadian GCC target: ${G_TARGET}")
    endif()

    set(source_id "${G_SOURCE_ID}")
    if(ALPHA_CANADIAN_LTO)
        if(NOT G_VERSION VERSION_EQUAL "16.2.0")
            message(FATAL_ERROR "No verified Windows LTO patch for GCC ${G_VERSION}")
        endif()
        set(patch "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/gcc-16.2-real192.patch")
        file(SHA256 "${patch}" patch_hash)
        string(APPEND source_id "|patch=${patch_hash}")
    endif()
    string(SHA256 key
        "canadian-gcc-v3|lto=${ALPHA_CANADIAN_LTO}|${G_SOURCE}|${source_id}|${args}|${G_ENVIRONMENT}")

    # Each variant owns its objects, but the installation is shared.
    set(active "${G_WORK}.active")
    file(LOCK "${G_WORK}.lock" GUARD FUNCTION TIMEOUT 7200)
    string(SUBSTRING "${key}" 0 16 revision)
    string(APPEND G_WORK "-${revision}")
    file(MAKE_DIRECTORY "${G_WORK}" "${G_PREFIX}")
    message(STATUS "Canadian GCC build directory: ${G_WORK}")

    if(EXISTS "${G_WORK}/key")
        file(READ "${G_WORK}/key" previous)

        if(NOT previous STREQUAL key)
            message(FATAL_ERROR
                "GCC configuration changed. Use a new work directory.")
        endif()
    else()
        file(WRITE "${G_WORK}/key" "${key}")
    endif()

    if(ALPHA_CANADIAN_LTO)
        alpha_canadian_patch_gcc(G_SOURCE "${G_SOURCE}" "${G_WORK}" "${patch}")
    endif()

    set(configure "${G_SOURCE}/configure")
    if(CMAKE_HOST_SYSTEM_NAME STREQUAL "MSYS")
        # Native gengtype reads paths from gtyp-input.list. MSYS translates
        # command line arguments only, so keep srcdir relative in Makefiles.
        file(RELATIVE_PATH configure "${G_WORK}" "${configure}")
        list(APPEND G_ENVIRONMENT "GIT_CEILING_DIRECTORIES=${G_WORK}")
    endif()

    if(NOT EXISTS "${G_WORK}/configured")
        execute_process(
            COMMAND "${CMAKE_COMMAND}" -E env
                ${G_ENVIRONMENT}
                "${shell}" "${configure}"
                ${args}
            WORKING_DIRECTORY "${G_WORK}"
            COMMAND_ERROR_IS_FATAL ANY
        )

        file(WRITE "${G_WORK}/configured" "${key}")
    endif()

    set(installed "")
    if(EXISTS "${active}")
        file(READ "${active}" installed)
    endif()
    if(NOT installed STREQUAL key OR NOT EXISTS
       "${G_PREFIX}/libexec/gcc/${G_TARGET}/${G_VERSION}/cc1.exe")

        execute_process(
            COMMAND "${CMAKE_COMMAND}" -E env
                ${G_ENVIRONMENT}
                "${make_tool}" -j1 configure-libcody
            WORKING_DIRECTORY "${G_WORK}"
            COMMAND_ERROR_IS_FATAL ANY
        )

        if(ALPHA_CANADIAN_LTO)

            execute_process(
                COMMAND "${CMAKE_COMMAND}" -E env
                    ${G_ENVIRONMENT}
                    "${make_tool}" "-j${G_JOBS}"
                    all-lto-plugin
                    "LDFLAGS=-static-libgcc -static-libstdc++"
                WORKING_DIRECTORY "${G_WORK}"
                COMMAND_ERROR_IS_FATAL ANY
            )

            foreach(file IN ITEMS
                liblto_plugin.la
                liblto_plugin.dll
            )
                if(NOT EXISTS "${G_WORK}/gcc/${file}")
                    message(FATAL_ERROR
                        "LTO plugin prerequisite missing: ${file}")
                endif()
            endforeach()

            execute_process(
                COMMAND "${CMAKE_COMMAND}" -E env
                    ${G_ENVIRONMENT}
                    "${make_tool}" -j1 configure-gcc
                WORKING_DIRECTORY "${G_WORK}"
                COMMAND_ERROR_IS_FATAL ANY
            )

            foreach(required IN ITEMS "ENABLE_LTO 1" "HAVE_LTO_PLUGIN 2" "HAVE_ZSTD_H 1")
                file(STRINGS "${G_WORK}/gcc/auto-host.h" definition
                    REGEX "^#define ${required}$")
                if(NOT definition)
                    message(FATAL_ERROR "Missing GCC configuration: ${required}")
                endif()
                message(STATUS "Verified GCC configuration: ${definition}")
            endforeach()

        endif()

        execute_process(
            COMMAND "${CMAKE_COMMAND}" -E env
                ${G_ENVIRONMENT}
                "${make_tool}" "-j${G_JOBS}" all-gcc
            WORKING_DIRECTORY "${G_WORK}"
            COMMAND_ERROR_IS_FATAL ANY
        )

        if(G_BUILD STREQUAL G_HOST AND G_TARGET MATCHES "-linux-gnu$")
            foreach(action IN ITEMS all install)
                execute_process(COMMAND "${CMAKE_COMMAND}" -E env ${G_ENVIRONMENT}
                    "${make_tool}" "-j${G_JOBS}" "${action}-target-libgcc"
                    "${action}-target-libatomic" "${action}-target-libstdc++-v3"
                    WORKING_DIRECTORY "${G_WORK}" COMMAND_ERROR_IS_FATAL ANY)
            endforeach()
        endif()

        file(REMOVE "${active}")
        execute_process(
            COMMAND "${CMAKE_COMMAND}" -E env
                ${G_ENVIRONMENT}
                "${make_tool}" -j1 install-gcc
            WORKING_DIRECTORY "${G_WORK}"
            COMMAND_ERROR_IS_FATAL ANY
        )

        if(ALPHA_CANADIAN_LTO)

            execute_process(
                COMMAND "${CMAKE_COMMAND}" -E env
                    ${G_ENVIRONMENT}
                    "${make_tool}" -j1 install-lto-plugin
                    "LDFLAGS=-static-libgcc -static-libstdc++"
                WORKING_DIRECTORY "${G_WORK}"
                COMMAND_ERROR_IS_FATAL ANY
            )

        endif()

    endif()

    foreach(driver IN ITEMS gcc g++ cpp)
        set(prefixed
            "${G_PREFIX}/bin/${G_TARGET}-${driver}.exe")

        set(native
            "${G_PREFIX}/bin/${driver}.exe")

        if(G_HOST STREQUAL G_TARGET AND EXISTS "${native}")
            file(COPY_FILE "${native}" "${prefixed}" ONLY_IF_DIFFERENT)
        elseif(NOT EXISTS "${prefixed}")
            message(FATAL_ERROR "Missing Canadian GCC driver: ${driver}")
        endif()
    endforeach()

    set(internal_tools cc1 cc1plus collect2)

    if(ALPHA_CANADIAN_LTO)
        list(APPEND internal_tools lto1 lto-wrapper)
    endif()

    foreach(tool IN LISTS internal_tools)
        if(NOT EXISTS
            "${G_PREFIX}/libexec/gcc/${G_TARGET}/${G_VERSION}/${tool}.exe")
            message(FATAL_ERROR
                "Missing GCC internal executable: ${tool}")
        endif()
    endforeach()

    if(ALPHA_CANADIAN_LTO)

        file(GLOB_RECURSE plugins
            LIST_DIRECTORIES FALSE
            "${G_PREFIX}/*lto_plugin*.dll"
        )

        if(NOT plugins)
            message(FATAL_ERROR
                "Windows-hosted LTO plugin DLL missing")
        endif()

        if(NOT EXISTS "${G_PREFIX}/bin/${G_TARGET}-lto-dump.exe"
           AND NOT EXISTS "${G_PREFIX}/bin/lto-dump.exe")
            message(FATAL_ERROR "Missing Windows-hosted lto-dump")
        endif()

        foreach(tool IN ITEMS gcc-ar gcc-ranlib gcc-nm)

            set(prefixed
                "${G_PREFIX}/bin/${G_TARGET}-${tool}.exe")

            set(native
                "${G_PREFIX}/bin/${tool}.exe")

            if(G_HOST STREQUAL G_TARGET AND EXISTS "${native}")
                file(COPY_FILE "${native}" "${prefixed}" ONLY_IF_DIFFERENT)
            elseif(NOT EXISTS "${prefixed}")
                message(FATAL_ERROR "Missing LTO archive tool: ${tool}")
            endif()

        endforeach()

        set(plugin
            "${G_PREFIX}/libexec/gcc/${G_TARGET}/${G_VERSION}/liblto_plugin.dll")

        if(NOT EXISTS "${plugin}")
            message(FATAL_ERROR
                "Expected LTO plugin not found: ${plugin}")
        endif()

        file(MAKE_DIRECTORY
            "${G_PREFIX}/lib/gcc/${G_TARGET}/${G_VERSION}"
            "${G_PREFIX}/lib/bfd-plugins"
        )

        file(COPY_FILE "${plugin}"
            "${G_PREFIX}/lib/gcc/${G_TARGET}/${G_VERSION}/liblto_plugin.dll"
            ONLY_IF_DIFFERENT
        )

        file(COPY_FILE "${plugin}"
            "${G_PREFIX}/lib/bfd-plugins/liblto_plugin.dll"
            ONLY_IF_DIFFERENT
        )

        set(plugin_real
            "${G_PREFIX}/lib/gcc/${G_TARGET}/${G_VERSION}/plugin/include/real.h")
        if(EXISTS "${plugin_real}")
            file(COPY_FILE "${G_SOURCE}/gcc/real.h" "${plugin_real}" ONLY_IF_DIFFERENT)
        endif()

        message(STATUS "Canadian LTO plugins: ${plugins}")

    endif()

    file(WRITE "${active}.tmp" "${key}")
    file(RENAME "${active}.tmp" "${active}")

    message(STATUS
        "Canadian GCC ready: ${G_HOST} -> ${G_TARGET}")
endfunction()
