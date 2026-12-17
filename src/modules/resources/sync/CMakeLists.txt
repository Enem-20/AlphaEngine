find_package(CURL 7.84 REQUIRED)
find_package(OpenSSL 1.1 REQUIRED COMPONENTS Crypto)
target_sources(AlphaResources PRIVATE RemoteAssets.cpp)
target_link_libraries(AlphaResources PRIVATE CURL::libcurl OpenSSL::Crypto)
target_compile_definitions(AlphaResources PRIVATE ALPHA_REMOTE_ASSETS=1)
install(FILES AlphaAssetServer.py DESTINATION tools)

if(BUILD_TESTING AND ALPHA_DYNAMIC_MODULES AND NOT CMAKE_CROSSCOMPILING)
    find_package(Python3 3.8 REQUIRED COMPONENTS Interpreter)
    add_executable(test_resource_sync "${PROJECT_SOURCE_DIR}/tests/resource_sync.cpp")
    target_link_libraries(test_resource_sync PRIVATE Alpha::Engine)
    add_dependencies(test_resource_sync AlphaResources)
    add_test(NAME resource_sync COMMAND Python3::Interpreter -B
        "${PROJECT_SOURCE_DIR}/tests/resource_sync.py" "${CMAKE_CURRENT_SOURCE_DIR}"
        "$<TARGET_FILE:test_resource_sync>" "$<TARGET_FILE:AlphaResources>")
    set_tests_properties(resource_sync PROPERTIES TIMEOUT 30)
endif()
