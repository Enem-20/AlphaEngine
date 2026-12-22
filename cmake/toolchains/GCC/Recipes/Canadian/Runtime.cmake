include_guard(GLOBAL)

include("${CMAKE_CURRENT_LIST_DIR}/Environment.cmake")

function(alpha_canadian_copy_directory source destination)
    if(NOT IS_DIRECTORY "${source}")
        message(FATAL_ERROR
            "Missing runtime directory: ${source}")
    endif()

    file(MAKE_DIRECTORY "${destination}")

    file(COPY "${source}/"
        DESTINATION "${destination}"
        USE_SOURCE_PERMISSIONS)
endfunction()

function(alpha_canadian_copy_matching source destination)
    if(NOT IS_DIRECTORY "${source}")
        return()
    endif()

    file(MAKE_DIRECTORY "${destination}")

    foreach(pattern IN LISTS ARGN)
        file(GLOB files
            LIST_DIRECTORIES FALSE
            "${source}/${pattern}")

        foreach(path IN LISTS files)
            get_filename_component(name "${path}" NAME)

            file(REAL_PATH "${path}" real)

            if(EXISTS "${real}" AND NOT IS_DIRECTORY "${real}")
                file(COPY_FILE
                    "${real}"
                    "${destination}/${name}"
                    ONLY_IF_DIFFERENT)
            endif()
        endforeach()
    endforeach()
endfunction()

function(alpha_canadian_install_runtime)
    cmake_parse_arguments(
        PARSE_ARGV 0 R
        ""
        "TARGET;VERSION;PREFIX;SOURCE_ROOT;SYSROOT;STDLIB;SDK;ABI"
        ""
    )

    if(R_UNPARSED_ARGUMENTS OR R_KEYWORDS_MISSING_VALUES)
        message(FATAL_ERROR "Invalid runtime request")
    endif()

    foreach(field IN ITEMS
        TARGET VERSION PREFIX SOURCE_ROOT ABI
    )
        if(NOT R_${field})
            message(FATAL_ERROR
                "Missing runtime field: ${field}")
        endif()
    endforeach()

    foreach(field IN ITEMS PREFIX SOURCE_ROOT)
        if(NOT IS_ABSOLUTE "${R_${field}}")
            message(FATAL_ERROR
                "Absolute runtime path required: ${field}")
        endif()
    endforeach()

    alpha_canadian_find_tool(
        cxx "${R_SOURCE_ROOT}" "${R_TARGET}" g++)

    alpha_canadian_check_compiler(
        "${cxx}" "${R_TARGET}" "${R_VERSION}")

    set(source_internal
        "${R_SOURCE_ROOT}/lib/gcc/${R_TARGET}/${R_VERSION}")

    set(destination_internal
        "${R_PREFIX}/lib/gcc/${R_TARGET}/${R_VERSION}")

    set(target_root "${R_PREFIX}/${R_TARGET}")

    file(MAKE_DIRECTORY
        "${destination_internal}"
        "${target_root}/lib"
        "${target_root}/include")

    execute_process(
        COMMAND "${cxx}" -print-libgcc-file-name
        OUTPUT_VARIABLE libgcc
        OUTPUT_STRIP_TRAILING_WHITESPACE
        COMMAND_ERROR_IS_FATAL ANY
    )

    if(NOT IS_ABSOLUTE "${libgcc}" OR
       NOT EXISTS "${libgcc}")
        message(FATAL_ERROR "Source libgcc missing")
    endif()

    file(REAL_PATH "${libgcc}" libgcc_real)
    file(REAL_PATH "${R_SOURCE_ROOT}" source_real)

    cmake_path(IS_PREFIX source_real
        "${libgcc_real}" NORMALIZE inside_source)

    if(NOT inside_source)
        message(FATAL_ERROR
            "libgcc resolved outside source compiler")
    endif()

    alpha_canadian_copy_matching(
        "${source_internal}"
        "${destination_internal}"
        "*.a" "*.o"
    )

    file(COPY_FILE
        "${libgcc_real}"
        "${destination_internal}/libgcc.a"
        ONLY_IF_DIFFERENT)

    foreach(directory IN ITEMS include include-fixed)
        if(IS_DIRECTORY "${source_internal}/${directory}")
            alpha_canadian_copy_directory(
                "${source_internal}/${directory}"
                "${destination_internal}/${directory}")
        endif()
    endforeach()

    if(R_TARGET STREQUAL "mipsel-none-elf")
        if(NOT R_ABI STREQUAL "mips1-o32-soft")
            message(FATAL_ERROR "Unsupported PS1 runtime ABI")
        endif()

        foreach(path IN ITEMS
            lib/libstdc++.a
            lib/libsupc++.a
            "include/c++/${R_VERSION}/meta"
            "include/c++/${R_VERSION}/format"
            "include/c++/${R_VERSION}/${R_TARGET}/bits/c++config.h"
        )
            if(NOT EXISTS "${R_STDLIB}/${path}")
                message(FATAL_ERROR
                    "Missing PS1 STL component: ${path}")
            endif()
        endforeach()

        alpha_canadian_copy_directory(
            "${R_STDLIB}/include"
            "${R_PREFIX}/runtime/include")

        alpha_canadian_copy_directory(
            "${R_STDLIB}/lib"
            "${R_PREFIX}/runtime/lib")

        if(R_SDK)
            alpha_canadian_copy_directory(
                "${R_SDK}/include/libpsn00b"
                "${R_PREFIX}/runtime/include/libpsn00b")
        endif()

        message(STATUS "Installed freestanding PS1 runtime")
        return()
    endif()

    set(headers "")

    set(candidates)
    if(R_STDLIB)
        list(APPEND candidates "${R_STDLIB}/include/c++/${R_VERSION}")
    endif()
    list(APPEND candidates
        "${R_SOURCE_ROOT}/include/c++/${R_VERSION}"
        "${R_SOURCE_ROOT}/${R_TARGET}/include/c++/${R_VERSION}"
        "${source_internal}/include/c++")
    foreach(candidate IN LISTS candidates)
        if(EXISTS "${candidate}/meta")
            set(headers "${candidate}")
            break()
        endif()
    endforeach()

    if(NOT headers)
        message(FATAL_ERROR
            "GCC ${R_VERSION} C++ headers missing")
    endif()

    alpha_canadian_copy_directory(
        "${headers}"
        "${R_PREFIX}/include/c++/${R_VERSION}")

    alpha_canadian_copy_directory(
        "${headers}"
        "${target_root}/include/c++/${R_VERSION}")

    set(library_patterns
        "libstdc++*"
        "libsupc++*"
        "libgcc*"
        "libatomic*"
        "libgomp*"
        "libquadmath*"
        "libssp*"
        "libwinpthread*"
    )

    foreach(directory IN ITEMS
        "${R_SOURCE_ROOT}/lib"
        "${R_SOURCE_ROOT}/lib64"
        "${R_SOURCE_ROOT}/${R_TARGET}/lib"
        "${source_internal}"
    )
        alpha_canadian_copy_matching(
            "${directory}"
            "${target_root}/lib"
            ${library_patterns}
        )
    endforeach()

    if(R_TARGET MATCHES "-linux-gnu$")
        if(NOT IS_DIRECTORY "${R_SYSROOT}/usr/include")
            message(FATAL_ERROR "Linux sysroot missing")
        endif()

        alpha_canadian_copy_directory(
            "${R_SYSROOT}"
            "${target_root}/sysroot")

        if(R_STDLIB)
            alpha_canadian_copy_matching("${R_STDLIB}/lib" "${target_root}/lib" libstdc++.a libsupc++.a)
        endif()
        alpha_canadian_copy_matching(
            "${target_root}/lib"
            "${R_PREFIX}/lib64"
            ${library_patterns}
        )

        alpha_canadian_copy_matching(
            "${target_root}/lib"
            "${destination_internal}"
            "libatomic*"
        )

        foreach(directory IN ITEMS
            "${R_SYSROOT}/lib/x86_64-linux-gnu"
            "${R_SYSROOT}/usr/lib/x86_64-linux-gnu"
        )
            alpha_canadian_copy_matching(
                "${directory}"
                "${target_root}/lib"
                "crt1.o" "Scrt1.o" "rcrt1.o"
                "crti.o" "crtn.o"
            )
        endforeach()

        foreach(path IN ITEMS
            libstdc++.a
            libsupc++.a
            libatomic_asneeded.a
        )
            if(NOT EXISTS "${target_root}/lib/${path}")
                message(FATAL_ERROR
                    "Missing Linux runtime component: ${path}")
            endif()
        endforeach()

        message(STATUS "Installed Linux GNU runtime")

    elseif(R_TARGET MATCHES "-mingw32$")
        set(source_target
            "${R_SOURCE_ROOT}/${R_TARGET}")

        alpha_canadian_copy_directory(
            "${source_target}/include"
            "${target_root}/include")

        alpha_canadian_copy_directory(
            "${source_target}/lib"
            "${target_root}/lib")

        alpha_canadian_copy_directory(
            "${source_target}/include"
            "${R_PREFIX}/include")

        alpha_canadian_copy_directory(
            "${source_target}/lib"
            "${R_PREFIX}/lib")

        foreach(directory IN ITEMS
            "${R_SOURCE_ROOT}/bin"
            "${source_target}/bin"
            "${source_target}/lib"
            "${source_internal}"
        )
            alpha_canadian_copy_matching(
                "${directory}"
                "${R_PREFIX}/bin"
                "*.dll"
            )
        endforeach()

        foreach(path IN ITEMS
            include/windows.h
            lib/libkernel32.a
            lib/crt2.o
            lib/libstdc++.a
        )
            if(NOT EXISTS "${target_root}/${path}")
                message(FATAL_ERROR
                    "Missing MinGW runtime component: ${path}")
            endif()
        endforeach()

        message(STATUS "Installed Windows GNU runtime")

    else()
        message(FATAL_ERROR
            "Unsupported runtime target: ${R_TARGET}")
    endif()
endfunction()
