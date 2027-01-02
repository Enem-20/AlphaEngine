find_package(Vulkan REQUIRED)
alpha_test(vulkan_stages)
target_sources(test_vulkan_stages PRIVATE
    "${renderer_dir}/vulkan/Compute.cpp"
    "${renderer_dir}/vulkan/Visibility.cpp"
    "${renderer_dir}/vulkan/Pipeline.cpp" "${renderer_dir}/vulkan/Textures.cpp"
    "${renderer_dir}/vulkan/PostProcess.cpp" "${renderer_dir}/vulkan/ShadowCache.cpp"
    "${renderer_dir}/vulkan/Presentation.cpp" "${renderer_dir}/Shader.cpp")
target_include_directories(test_vulkan_stages PRIVATE "${renderer_dir}"
    "${PROJECT_BINARY_DIR}/external/AlphaRenderer/vulkan/shaders")
target_link_libraries(test_vulkan_stages PRIVATE Vulkan::Vulkan)
foreach(name IN ITEMS vulkan_vertex stages patch vulkan_shadow)
    alpha_shader_command("${CMAKE_CURRENT_SOURCE_DIR}/${name}.slang"
                        "${CMAKE_CURRENT_BINARY_DIR}/vk-${name}.ashader")
    target_sources(test_vulkan_stages PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/vk-${name}.ashader")
endforeach()
add_dependencies(test_vulkan_stages AlphaRenderer test_slang)
set_tests_properties(vulkan_stages PROPERTIES FAIL_REGULAR_EXPRESSION "Validation Error;VUID-")
