if(TARGET Alpha::Authoring)
    return()
endif()

# Build the importers for the host that consumes the SDK. Only their public
# contracts are needed to compile an editor or another authoring client.
get_target_property(alpha_authoring_installed Alpha::Engine IMPORTED)
if(alpha_authoring_installed)
    set(authoring_src "${CMAKE_CURRENT_LIST_DIR}/pack/models")
    set(authoring_loaders "${authoring_src}")
    set(authoring_stb "${CMAKE_CURRENT_LIST_DIR}/pack/stb")
    add_library(AlphaAuthoringFBX STATIC EXCLUDE_FROM_ALL "${CMAKE_CURRENT_LIST_DIR}/pack/ufbx/ufbx.c")
    if(NOT CMAKE_C_COMPILER_LOADED)
        set_source_files_properties("${CMAKE_CURRENT_LIST_DIR}/pack/ufbx/ufbx.c" PROPERTIES LANGUAGE CXX)
    endif()
    target_include_directories(AlphaAuthoringFBX PUBLIC "${CMAKE_CURRENT_LIST_DIR}/pack/ufbx")
    set(authoring_fbx AlphaAuthoringFBX)
else()
    set(authoring_src "${CMAKE_CURRENT_LIST_DIR}/../src/engine/authoring")
    set(authoring_loaders "${CMAKE_CURRENT_LIST_DIR}/../src/modules/resources/loaders")
    set(authoring_stb "${ALPHA_STB_DIR}")
    set(authoring_fbx ufbx)
endif()

add_library(AlphaAuthoring STATIC EXCLUDE_FROM_ALL
    "${authoring_src}/ImageDecode.cpp"
    "${authoring_src}/ModelImport.cpp"
    "${authoring_src}/AnimationFBX.cpp")
add_library(Alpha::Authoring ALIAS AlphaAuthoring)
target_include_directories(AlphaAuthoring PRIVATE "${authoring_loaders}")
target_include_directories(AlphaAuthoring SYSTEM PRIVATE "${authoring_stb}")
target_link_libraries(AlphaAuthoring PUBLIC Alpha::Engine PRIVATE ${authoring_fbx})
unset(alpha_authoring_installed)
unset(authoring_src)
unset(authoring_loaders)
unset(authoring_stb)
unset(authoring_fbx)
