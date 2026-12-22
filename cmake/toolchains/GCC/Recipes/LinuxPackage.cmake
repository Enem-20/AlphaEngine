include_guard(GLOBAL)

include("${CMAKE_CURRENT_LIST_DIR}/../../Lifecycle.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/ValidateLinux.cmake")

function(alpha_install_gnu_linux_package prefix)
    message(FATAL_ERROR
        "GNU_LINUX_PACKAGE supports prebuilt imports only. "
        "Use the existing source recipe to build GCC.")
endfunction()

alpha_register_toolchain_recipe(
    NAME GNU_LINUX_PACKAGE
    PROVIDER GCC
    INSTALL alpha_install_gnu_linux_package
    VALIDATE alpha_validate_gnu_linux
)
