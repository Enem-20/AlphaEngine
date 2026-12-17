foreach(version IN ITEMS 1 2 3)
    set(target Service${version})
    add_library(${target} SHARED Plugin.cpp)
    alpha_module(${target})
    target_compile_definitions(${target} PRIVATE API_VERSION=${version})
    set_target_properties(${target} PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/fixtures"
        LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/fixtures")
endforeach()
