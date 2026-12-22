# Nested presets get their own CMake cache. Keep package and installation
# policy identical even when the caller used -D instead of the environment.
function(alpha_bootstrap_args out)
    set(args)
    foreach(name IN ITEMS
            ALPHA_TOOLCHAIN_V2_PACKAGES ALPHA_TOOLCHAIN_V2_URL ALPHA_TOOLCHAIN_V2_LOCK
            ALPHA_TOOLCHAIN_V2_CACHE ALPHA_TOOLCHAIN_V2_OFFLINE ALPHA_TOOLCHAIN_OFFLINE
            ALPHA_TOOLCHAIN_AUTO_ACQUIRE ALPHA_TOOLCHAIN_ALLOW_SOURCE ALPHA_USE_PREBUILT_TOOLCHAINS
            ALPHA_GCC_BUILD_JOBS ALPHA_GCC_BOOTSTRAP ALPHA_USE_MANAGED_NATIVE_GCC
            ALPHA_MSYS2_ROOT ALPHA_INSTALL_SYSTEM_DEPENDENCIES ALPHA_SHADER_TOOLS_JOBS
            ALPHA_WINDOWS_TOOLCHAIN ALPHA_LINUX_TOOLCHAIN ALPHA_PS1_GCC_JOBS
            ALPHA_PS1_SDK ALPHA_PS1_GXX ALPHA_PS1_STDLIB ALPHA_FETCH_PS1_SDK)
        if(DEFINED ${name} AND (NOT "${${name}}" STREQUAL "" OR name STREQUAL "ALPHA_TOOLCHAIN_V2_URL"))
            list(APPEND args "-D${name}=${${name}}")
        endif()
    endforeach()
    set(${out} "${args}" PARENT_SCOPE)
endfunction()
