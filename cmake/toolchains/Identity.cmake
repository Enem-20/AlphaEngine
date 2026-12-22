include_guard(GLOBAL)

function(alpha_toolchain_host_identity os_out arch_out abi_out)
    include("${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../host-tools/HostABI.cmake")

    cmake_host_system_information(
        RESULT arch
        QUERY OS_PLATFORM
    )

    string(TOLOWER "${arch}" arch)

    if(arch MATCHES "^(amd64|x64|x86_64)$")
        set(arch x86_64)
    elseif(arch MATCHES "^(arm64|aarch64)$")
        set(arch aarch64)
    endif()

    alpha_host_abi(abi)

    set(${os_out} "${CMAKE_HOST_SYSTEM_NAME}" PARENT_SCOPE)
    set(${arch_out} "${arch}" PARENT_SCOPE)
    set(${abi_out} "${abi}" PARENT_SCOPE)
endfunction()

function(alpha_toolchain_identity out)
    cmake_parse_arguments(
        PARSE_ARGV 1 I
        ""
        "PROVIDER;VERSION;HOST_OS;HOST_ARCH;HOST_ABI;TARGET_TRIPLE;TARGET_ABI;SYSROOT_ID;RECIPE_ID"
        ""
    )

    if(I_UNPARSED_ARGUMENTS OR I_KEYWORDS_MISSING_VALUES)
        message(FATAL_ERROR "Invalid toolchain identity arguments")
    endif()

    foreach(field IN ITEMS
        PROVIDER
        VERSION
        HOST_OS
        HOST_ARCH
        HOST_ABI
        TARGET_TRIPLE
        TARGET_ABI
        RECIPE_ID
    )
        if(NOT DEFINED I_${field} OR "${I_${field}}" STREQUAL "")
            message(FATAL_ERROR
                "Missing toolchain identity field: ${field}")
        endif()
    endforeach()

    string(TOUPPER "${I_PROVIDER}" I_PROVIDER)
    string(TOLOWER "${I_HOST_OS}" I_HOST_OS)
    string(TOLOWER "${I_HOST_ARCH}" I_HOST_ARCH)
    string(TOLOWER "${I_TARGET_TRIPLE}" I_TARGET_TRIPLE)

    if(I_HOST_ARCH MATCHES "^(amd64|x64|x86_64)$")
        set(I_HOST_ARCH x86_64)
    elseif(I_HOST_ARCH MATCHES "^(arm64|aarch64)$")
        set(I_HOST_ARCH aarch64)
    endif()

    set(identity "alpha-toolchain-identity-v2\n")

    foreach(field IN ITEMS
        PROVIDER
        VERSION
        HOST_OS
        HOST_ARCH
        HOST_ABI
        TARGET_TRIPLE
        TARGET_ABI
        SYSROOT_ID
        RECIPE_ID
    )
        string(LENGTH "${I_${field}}" length)

        string(APPEND identity
            "${field}:${length}:${I_${field}}\n")
    endforeach()

    string(SHA256 key "${identity}")

    set(${out} "${key}" PARENT_SCOPE)
endfunction()
