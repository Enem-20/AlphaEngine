set(CMAKE_TOOLCHAIN_FILE "${CMAKE_CURRENT_LIST_DIR}/Toolchain.cmake" CACHE FILEPATH "Pentium DOS toolchain")
project(AlphaEngine VERSION 0.42.0 LANGUAGES CXX)
if(NOT CMAKE_SYSTEM_NAME STREQUAL "Generic" OR NOT CMAKE_SYSTEM_PROCESSOR STREQUAL "i586"
        OR NOT CMAKE_CXX_COMPILER_ID STREQUAL "GNU" OR NOT CMAKE_SIZEOF_VOID_P EQUAL 4)
    message(FATAL_ERROR "Use the DOS Toolchain.cmake with multilib GCC in a fresh build directory.")
endif()
if(CMAKE_INSTALL_PREFIX_INITIALIZED_TO_DEFAULT)
    set(CMAKE_INSTALL_PREFIX "${PROJECT_BINARY_DIR}/install" CACHE PATH "DOS SDK directory" FORCE)
endif()
set(backend "${PROJECT_SOURCE_DIR}/src/engine/platform/dos")
set(api "${PROJECT_BINARY_DIR}/sdk/include")
configure_file(src/contracts/Reflection.hpp "${api}/Alpha/Contracts/Reflection.hpp" COPYONLY)
configure_file(src/engine/core/TextStream.hpp "${api}/Alpha/Engine/TextStream.hpp" COPYONLY)
configure_file(src/engine/scene/Archetype.hpp "${api}/Alpha/Engine/Archetype.hpp" COPYONLY)
configure_file("${backend}/DOS.hpp" "${api}/Alpha/Engine/DOS.hpp" COPYONLY)

add_library(AlphaEngine STATIC "${backend}/DOS.cpp" "${backend}/Entry.cpp"
    src/engine/platform/freestanding/Memory.cpp)
add_library(Alpha::Engine ALIAS AlphaEngine)
set_target_properties(AlphaEngine PROPERTIES EXPORT_NAME Engine)
target_include_directories(AlphaEngine PUBLIC "$<BUILD_INTERFACE:${api}>" "$<INSTALL_INTERFACE:include>")
target_compile_features(AlphaEngine PUBLIC cxx_std_20)
target_compile_definitions(AlphaEngine PUBLIC ALPHA_DOS=1)
target_compile_options(AlphaEngine PUBLIC -m16 -march=pentium -mno-mmx -mno-sse -mno-sse2
    -Os -ffreestanding -fno-pie -fno-exceptions -fno-rtti -fno-threadsafe-statics
    -fno-stack-protector -fno-unwind-tables -fno-asynchronous-unwind-tables -ffunction-sections -fdata-sections)
target_compile_options(AlphaEngine PRIVATE -fno-tree-loop-distribute-patterns)
include("${backend}/Application.cmake")

set(package lib/cmake/AlphaEngine)
include(CMakePackageConfigHelpers)
write_basic_package_version_file("${PROJECT_BINARY_DIR}/AlphaEngineConfigVersion.cmake"
    VERSION "${PROJECT_VERSION}" COMPATIBILITY SameMinorVersion)
install(TARGETS AlphaEngine EXPORT AlphaEngineTargets ARCHIVE DESTINATION lib)
install(EXPORT AlphaEngineTargets NAMESPACE Alpha:: DESTINATION "${package}")
install(DIRECTORY "${api}/" DESTINATION include)
install(FILES "${backend}/Application.cmake" "${backend}/COM.ld" "${backend}/AlphaEngineConfig.cmake"
    "${CMAKE_CURRENT_LIST_DIR}/Toolchain.cmake" "${PROJECT_BINARY_DIR}/AlphaEngineConfigVersion.cmake"
    DESTINATION "${package}")
install(FILES LICENSE DESTINATION licenses RENAME AlphaEngine.txt)

option(ALPHA_DOS_EXAMPLE "Build Pixel Relay for DOS" ON)
if(ALPHA_DOS_EXAMPLE)
    enable_testing()
    add_subdirectory(src/examples/DOS)
    install(DIRECTORY src/examples/DOS DESTINATION examples)
    install(FILES src/examples/Pentium/Game.hpp DESTINATION examples/Pentium)
    add_test(NAME dos_library COMMAND "${CMAKE_COMMAND}" "-DBUILD=${PROJECT_BINARY_DIR}"
        "-DGENERATOR=${CMAKE_GENERATOR}" -P "${PROJECT_SOURCE_DIR}/src/examples/DOS/Consumer.cmake")
endif()
