include_guard(GLOBAL)

function(alpha_host_id out host_os host_arch)
    string(TOLOWER "${host_os}" os)
    string(TOLOWER "${host_arch}" arch)

    if(arch MATCHES "^(amd64|x86_64|x64)$")
        set(arch x86_64)
    elseif(arch MATCHES "^(arm64|aarch64)$")
        set(arch aarch64)
    elseif(arch MATCHES "^(riscv64)$")
        set(arch riscv64)
    else()
        message(FATAL_ERROR
            "Unsupported host architecture: ${arch}")
    endif()

    if(os STREQUAL "darwin")
        set(os macos)
    elseif(NOT os MATCHES "^(linux|windows|macos)$")
        message(FATAL_ERROR
            "Unsupported host operating system: ${os}")
    endif()

    set(${out} "${os}-${arch}" PARENT_SCOPE)
endfunction()

function(alpha_select_host out)
    cmake_host_system_information(RESULT arch QUERY OS_PLATFORM)
    alpha_host_id(host "${CMAKE_HOST_SYSTEM_NAME}" "${arch}")
    set(${out} "${host}" PARENT_SCOPE)
endfunction()

# A generated game copied from Windows may have lost POSIX executable bits.
# Limit repairs to the bundled host's regular, verified bin files.
function(alpha_restore_host_permissions root)
    if(NOT CMAKE_HOST_UNIX)
        return()
    endif()
    alpha_select_host(host)
    set(dir "${root}/${host}")
    if(NOT EXISTS "${dir}/HostToolsManifest.json")
        return()
    endif()
    file(READ "${dir}/HostToolsManifest.json" manifest)
    file(GLOB files LIST_DIRECTORIES FALSE RELATIVE "${dir}" "${dir}/bin/*")
    foreach(file IN LISTS files)
        set(path "${dir}/${file}")
        if(IS_SYMLINK "${path}")
            continue()
        endif()
        execute_process(COMMAND test -x "${path}" RESULT_VARIABLE missing)
        if(missing)
            string(JSON executable ERROR_VARIABLE error GET "${manifest}" files "${file}" executable)
            if(NOT error AND executable)
                string(JSON expected GET "${manifest}" files "${file}" sha256)
                file(SHA256 "${path}" actual)
                if(NOT actual STREQUAL expected)
                    message(FATAL_ERROR "Host tool checksum mismatch: ${path}")
                endif()
                execute_process(COMMAND chmod +x "${path}" COMMAND_ERROR_IS_FATAL ANY)
            endif()
        endif()
    endforeach()
endfunction()

function(alpha_host_executable out root name)
    alpha_select_host(host)

    if(host MATCHES "^windows-")
        set(suffix ".exe")
    else()
        set(suffix "")
    endif()

    set(executable
        "${root}/${host}/bin/${name}${suffix}")

    if(NOT EXISTS "${executable}")
        message(FATAL_ERROR
            "Missing host executable: ${executable}")
    endif()

    set(${out} "${executable}" PARENT_SCOPE)
endfunction()
