include("${CMAKE_CURRENT_LIST_DIR}/PackTool.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/SceneScripts.cmake")

function(alpha_mesh_backend root platform)
    if(platform STREQUAL "PS1")
        set(mesh "${PROJECT_SOURCE_DIR}/external/preloaded/cmakelibs/AlphaRenderer/internal/Backends/ps1/Ps1MeshBackend.hpp")
    else()
        set(mesh "${PROJECT_SOURCE_DIR}/src/engine/graphics/detail/SoftwareMeshBackend.hpp")
    endif()
    configure_file("${mesh}" "${root}/Renderer/detail/MeshBackend.hpp" COPYONLY)
endfunction()

function(alpha_fixed_headers sdk)
    set(engine "${PROJECT_SOURCE_DIR}/src/engine")
    foreach(header IN ITEMS Components Geometry Hierarchy SpriteClip)
        configure_file("${engine}/scene/levels/${header}.hpp" "${sdk}/Levels/${header}.hpp" COPYONLY)
    endforeach()
    include("${engine}/serialization/FixedFields.cmake")
    alpha_fixed_fields("${sdk}/detail")
    alpha_mesh_backend("${sdk}/.." "${ALPHA_PLATFORM}")
    foreach(header IN ITEMS core/detail/GameBuffer.hpp resources/detail/GameArenas.hpp resources/detail/ResourcePool.hpp serialization/detail/RecordReflection.hpp
            resources/detail/WorldArchive.hpp resources/detail/WorldSaveLayout.hpp resources/detail/WorldState.hpp resources/detail/WorldDelta.hpp resources/detail/WorldHistory.hpp resources/detail/WorldTravellers.hpp
            resources/detail/AssetTransfers.hpp resources/detail/StreamModels.hpp resources/detail/WorldReader.hpp resources/detail/DiscTransfer.hpp resources/detail/DiscReadWindow.hpp resources/detail/ArchiveStartup.hpp
            serialization/detail/FixedBytes.hpp serialization/detail/FixedSchema.hpp serialization/detail/FieldVisitor.hpp
            scripting/detail/ScriptReflection.hpp scripting/detail/ScriptFields.hpp scripting/detail/SceneBehaviours.hpp
            graphics/detail/FrameLayers.hpp graphics/detail/DesktopLights2D.hpp graphics/detail/FixedLights2D.hpp
            graphics/detail/SightFog2D.hpp graphics/detail/SpriteShadowCache2D.hpp
            graphics/detail/CompactAtlas.hpp graphics/detail/GlowTexture.hpp
            graphics/detail/LightComposite2D.hpp graphics/detail/StaticLightGrid2D.hpp
            graphics/detail/ShaftLighting2D.hpp graphics/detail/LightEffects2D.hpp
            core/detail/SessionStorage.hpp core/detail/RuntimeAccess.hpp
            core/detail/RuntimeServices.hpp core/detail/PackedHost.hpp scene/detail/PackedArchive.hpp scene/detail/ObjectCreations.hpp
            modules/detail/ModuleEntry.hpp modules/detail/StaticModules.hpp
            scene/detail/SceneCodec.hpp scene/detail/ComponentArena.hpp scene/detail/SceneTraversal.hpp graphics/detail/SceneGeometry.hpp
            scene/detail/SceneColumns.hpp scene/detail/SceneObjects.hpp scene/detail/TypedScene.hpp core/detail/GameSession.hpp
            graphics/detail/Primitive.hpp graphics/detail/FarProjection.hpp graphics/detail/BoxProjection.hpp graphics/detail/PackedModel.hpp resources/detail/PackedResources.hpp resources/detail/PackedSlots.hpp graphics/detail/SceneMaterials.hpp graphics/detail/RectangleCache.hpp
            graphics/detail/SceneMaterialAssets.hpp graphics/detail/MaterialClass.hpp
            graphics/detail/SceneMaterialTypes.hpp graphics/detail/MaterialSampling.hpp scripting/detail/SceneScriptDiscovery.hpp)
        cmake_path(GET header FILENAME name)
        configure_file("${engine}/${header}" "${sdk}/detail/${name}" COPYONLY)
    endforeach()
    foreach(header IN ITEMS core/Basis.hpp core/FrameClock.hpp core/FrameProfiler.hpp core/GameApplication.hpp core/GameList.hpp core/Point2D.hpp
            core/TextStream.hpp core/Sequence.hpp core/SimulationRandom.hpp core/AudioTransition.hpp core/Cinematic.hpp
            core/SimulationFeatures.hpp core/AdaptiveUpdate.hpp core/Datagram.hpp core/Authority.hpp core/Replication.hpp
            core/NetworkSession.hpp core/NetworkCharacter.hpp core/NetworkMetrics.hpp core/NetworkProfile.hpp
            core/NetworkComponents.hpp core/NetworkFields.hpp core/SceneReplication.hpp core/SceneSession.hpp
            core/ScenePrediction.hpp core/SceneSecurity.hpp core/SceneReplicas.hpp core/SecureDatagram.hpp
            core/NetworkDelta.hpp core/NetworkSimulation.hpp
            core/NetworkTraffic.hpp core/NetworkReliable.hpp core/NetworkPackets.hpp core/NetworkMonitor.hpp
            graphics/Animator.hpp graphics/SkinnedMeshRenderer.hpp graphics/AnimationActor.hpp graphics/Lighting3D.hpp graphics/RenderQuality.hpp graphics/LightingFields.hpp
            graphics/Animation.hpp graphics/AnimationMotion.hpp graphics/AnimationLayers.hpp graphics/AnimationPhysics.hpp graphics/AnimationSkin.hpp graphics/Particles.hpp
            scene/BehaviorTrace.hpp
            graphics/LightSettings2D.hpp graphics/SpriteLighting2D.hpp graphics/LightShader2D.hpp
            graphics/PlayerInput2D.hpp graphics/Display2D.hpp graphics/DialogueInput.hpp graphics/SpriteBatch2D.hpp graphics/SceneLights2D.hpp graphics/SpriteShadow2D.hpp
            graphics/PanelCanvas.hpp graphics/PanelData.hpp graphics/PanelLayout.hpp graphics/PanelWidgets.hpp graphics/WidgetStyle.hpp graphics/PanelStyleSheet.hpp platform/desktop/Gamepad.hpp scene/Dialogue.hpp scene/FixedDialogue.hpp scene/SceneApplication.hpp scene/SceneViews.hpp scene/ObjectRef.hpp scene/ComponentRef.hpp scene/SourceIndex.hpp graphics/SplitScreen.hpp scene/BehaviorCall.hpp scene/SystemOrder.hpp scene/ComponentSystems.hpp scene/Archetype.hpp scene/SceneResources.hpp scene/SceneStorage.hpp scene/SceneSelection.hpp graphics/PlayerPorts.hpp graphics/WidgetLayout.hpp
            graphics/BitmapFont.hpp graphics/FontText.hpp graphics/FixedFont.hpp graphics/WidgetCanvas.hpp graphics/DialogueView.hpp graphics/CameraProjection2D.hpp graphics/Motion2D.hpp graphics/LightField2D.hpp graphics/LightShaft2D.hpp graphics/ShadowMap2D.hpp graphics/Visibility2D.hpp graphics/FixedVisibility2D.hpp
            scene/SpatialIndex.hpp scene/SceneSpatial.hpp physics/PhysicsQueries.hpp physics/CharacterController3D.hpp physics/NavMesh.hpp
            physics/AdvancedPhysics.hpp physics/CollisionIndex.hpp physics/CollisionGeometry.hpp physics/PhysicsJoints.hpp physics/PhysicsComponents.hpp
            physics/AI.hpp physics/NavDynamic.hpp physics/NpcComponents.hpp physics/NpcCrowd.hpp physics/NpcNavigation.hpp physics/NpcSystem.hpp
            physics/PhysicsEffects.hpp physics/SceneEffects.hpp
            physics/CharacterMotor.hpp physics/CharacterMotorSystem.hpp graphics/AnimationMotionLink.hpp graphics/CharacterLod.hpp
            physics/CharacterLocomotion.hpp graphics/Spline3D.hpp graphics/CameraRig3D.hpp graphics/CameraMotion3D.hpp graphics/CameraRigSystem.hpp
            core/Simulation.hpp core/InputReplay.hpp graphics/RenderInterpolation.hpp
            physics/PhysicsScalar.hpp physics/PortableContact.hpp physics/PortablePhysics.hpp physics/PortableScene.hpp
            physics/RigidBody.hpp physics/Physics2D.hpp physics/Physics3D.hpp physics/NativeScene.hpp physics/ScenePhysics.hpp physics/PhysicsReplacement.hpp physics/Controller2D.hpp physics/Interaction2D.hpp
            core/Game.hpp core/GameLoop.hpp core/Launch.hpp core/Runtime.hpp core/Shared.hpp core/Settings.hpp scene/GameObject.hpp
            scripting/Script.hpp graphics/MeshRenderer.hpp graphics/MeshLod.hpp graphics/MeshTint.hpp graphics/Panel.hpp graphics/Column.hpp graphics/Screen.hpp graphics/Material.hpp graphics/Drawable.hpp
            core/GameInput.hpp core/GameDevice.hpp core/GameSettings.hpp
            core/GameLimits.hpp scene/GameScene.hpp resources/GameResources.hpp
            graphics/GameUI.hpp graphics/WidgetNames.hpp graphics/WidgetStorage.hpp graphics/WidgetLayoutPolicy.hpp graphics/WidgetSchema.hpp graphics/WidgetTree.hpp graphics/WidgetProperties.hpp graphics/GameHud.hpp graphics/JsonUI.hpp graphics/CanvasExport.hpp graphics/LuaUI.hpp graphics/GameMesh.hpp graphics/GameFrame.hpp graphics/GameWindows.hpp
            threading/GameJobs.hpp resources/GameFiles.hpp scripting/GameLua.hpp
            scene/FixedScene.hpp scene/FixedMath.hpp scene/GameMath.hpp scripting/FixedScript.hpp threading/InlineJobs.hpp
            graphics/Camera3D.hpp graphics/Primitive3D.hpp graphics/FixedMesh.hpp graphics/Frame.hpp graphics/UI.hpp graphics/UIGroup.hpp graphics/AdaptiveLayout.hpp graphics/FixedUI.hpp
            graphics/GameMaterial.hpp graphics/FixedAtlas.hpp resources/WorldStream.hpp resources/RegionAssets.hpp
            resources/WorldObjects.hpp resources/AudioScene.hpp resources/AudioMixer.hpp resources/SpatialAudio.hpp
            resources/WorldChunk.hpp resources/SceneWorld.hpp resources/WorldAssets.hpp
            resources/AssetStream.hpp
            resources/GameAudio.hpp resources/GameAssets.hpp resources/GameMemory.hpp
            resources/Asset.hpp resources/RuntimeResources.hpp resources/FixedResources.hpp serialization/FixedArchive.hpp serialization/FixedGraph.hpp
            serialization/SaveExtension.hpp serialization/FixedSceneSave.hpp serialization/GameSlot.hpp serialization/GameArchive.hpp)
        cmake_path(GET header FILENAME name)
        configure_file("${engine}/${header}" "${sdk}/${name}" COPYONLY)
    endforeach()
endfunction()

function(alpha_pack_assets target output generated)
    if(NOT game_ASSETS)
        set(game_ASSETS assets)
    endif()
    cmake_path(ABSOLUTE_PATH game_ASSETS NORMALIZE)
    alpha_prepare_packer()
    file(GLOB_RECURSE files CONFIGURE_DEPENDS "${game_ASSETS}/*")
    set(pack_assets "${game_ASSETS}")
    set(stage_imports "")
    if(ALPHA_IMPORTED_ASSETS)
        file(GLOB_RECURSE cooked "${ALPHA_IMPORTED_ASSETS}/*")
        if(cooked)
            set(pack_assets "${CMAKE_CURRENT_BINARY_DIR}/packed/${target}.assets")
            list(APPEND files ${cooked} "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/scripts/game/SyncAssets.cmake")
            set(stage_imports COMMAND "${CMAKE_COMMAND}" "-DASSETS=${game_ASSETS}"
                "-DIMPORTED_ASSETS=${ALPHA_IMPORTED_ASSETS}" "-DDEST=${pack_assets}"
                "-DMANIFEST=${pack_assets}.txt" -P "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/scripts/game/SyncAssets.cmake")
        endif()
    endif()
    set(manifest "${CMAKE_CURRENT_BINARY_DIR}/packed/${target}.list")
    set(pack_options)
    if(COMMAND psn00bsdk_add_cd_image)
        list(APPEND pack_options --local-scenes)
        if(ALPHA_PS1_COMPACT)
            list(APPEND pack_options --ps1)
        endif()
        # The editor keeps immutable terrain versions so Undo remains safe.
        # Track code references only for projects with multiple generations.
        if(IS_DIRECTORY "${game_ASSETS}/models/terrain" AND NOT EXISTS "${game_ASSETS}/terrain.keep")
            file(GLOB terrain_dirs CONFIGURE_DEPENDS "${game_ASSETS}/models/terrain/*_*")
            list(LENGTH terrain_dirs terrain_count)
            if(terrain_count GREATER 1)
                file(GLOB_RECURSE terrain_inputs CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*"
                    "${CMAKE_CURRENT_SOURCE_DIR}/include/*" "${CMAKE_CURRENT_SOURCE_DIR}/scripts/*")
                list(APPEND files ${terrain_inputs})
                list(APPEND pack_options --terrain-project "${CMAKE_CURRENT_SOURCE_DIR}")
            endif()
        endif()
        if(ALPHA_PS1_OMIT_SOURCES)
            list(APPEND pack_options --omit-sources)
        endif()
    endif()
    file(CONFIGURE OUTPUT "${manifest}" CONTENT "${pack_options}\n${files}" @ONLY)
    set(bindings "${generated}/Alpha/Engine/GameMaterials.hpp")
    add_custom_command(OUTPUT "${output}" BYPRODUCTS "${bindings}"
        ${stage_imports}
        COMMAND "$<TARGET_FILE:Alpha::Pack>" "${pack_assets}" "${output}" "${bindings}" ${pack_options}
        DEPENDS AlphaPackBuild "$<TARGET_FILE:Alpha::Pack>" "${manifest}" ${files}
        VERBATIM)
    add_custom_target(${target}Archive DEPENDS "${output}")
    add_dependencies(${target} ${target}Archive)
endfunction()

function(alpha_portable_game target)
    set(widget_api "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/scripts/AlphaWidgets.lua")
    if(EXISTS "${widget_api}")
        configure_file("${widget_api}" "${CMAKE_BINARY_DIR}/lua/AlphaWidgets.lua" COPYONLY)
    endif()
    set(device "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../src/engine/platform")
    if(EXISTS "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/platform/Entry.cpp")
        set(device "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/platform")
    endif()
    set(alpha_device_source "${device}" PARENT_SCOPE)
    set(generated "${CMAKE_CURRENT_BINARY_DIR}/game-data/${target}")
    set(alpha_game_generated "${generated}" PARENT_SCOPE)
    if(COMMAND psn00bsdk_add_cd_image)
        set(pack "${CMAKE_CURRENT_BINARY_DIR}/${target}.pak")
        set(alpha_game_archive "${pack}" PARENT_SCOPE)
    else()
        set(pack "${CMAKE_CURRENT_BINARY_DIR}/packed/${target}.pak")
    endif()
    alpha_pack_assets(${target} "${pack}" "${generated}")
    if(NOT COMMAND psn00bsdk_add_cd_image)
        target_compile_definitions(${target} PRIVATE ALPHA_GAME_PACK="${target}.pak")
        add_custom_target(${target}DeployArchive
            COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:${target}>"
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${pack}" "$<TARGET_FILE_DIR:${target}>/${target}.pak"
            DEPENDS "${pack}" VERBATIM)
        add_dependencies(${target}DeployArchive ${target}Archive)
        add_dependencies(${target} ${target}DeployArchive)
        install(FILES "${pack}" DESTINATION bin)
    endif()
    target_sources(${target} PRIVATE "${device}/Entry.cpp")
    cmake_path(ABSOLUTE_PATH game_MAIN NORMALIZE OUTPUT_VARIABLE main)
    cmake_path(GET main PARENT_PATH source)
    if(game_OWN_MAIN AND game_DEVICE_ENTRY)
        message(FATAL_ERROR "OWN_MAIN and DEVICE_ENTRY are mutually exclusive")
    elseif(game_OWN_MAIN)
        target_compile_definitions(${target} PRIVATE ALPHA_OWN_MAIN=1)
    elseif(game_DEVICE_ENTRY)
        target_compile_definitions(${target} PRIVATE ALPHA_DEVICE_ENTRY=1)
    endif()
    file(GLOB config CONFIGURE_DEPENDS "${source}/game.config.cpp")
    if(config)
        target_sources(${target} PRIVATE "${config}")
        target_compile_definitions(${target} PRIVATE ALPHA_CUSTOM_GAME_CONFIG=1)
    endif()
    if(NOT game_SCRIPTS)
        set(game_SCRIPTS "${source}/scripts/cpp")
    endif()
    if(NOT game_LUA)
        set(game_LUA "${source}/scripts/lua")
    endif()
    cmake_path(ABSOLUTE_PATH game_SCRIPTS NORMALIZE)
    cmake_path(ABSOLUTE_PATH game_LUA NORMALIZE)
    set_property(TARGET ${target} PROPERTY ALPHA_GAME_PACKED TRUE)
    target_compile_definitions(${target} PRIVATE ALPHA_PACKED_GAME=1)
    include("${CMAKE_CURRENT_FUNCTION_LIST_DIR}/GameLimits.cmake")
    alpha_game_limits(${target} "${generated}" "${game_LIMITS}")
    alpha_scene_scripts(${target} "${generated}" "${game_SCRIPTS}")
    alpha_game_scripts(${target} "${generated}" "${game_LUA}")
endfunction()

# Return a constexpr reference to a zero-terminated char array. #embed emits
# unsigned bytes, so direct initialization of signed char would reject UTF-8.
function(alpha_embed_text out path base)
    set(expression [=[
[]() -> const auto& {
    constexpr unsigned char bytes[]{
#embed @resource@ suffix(,)
        0};
    struct Text { char data[sizeof bytes]; };
    static constexpr auto text = __builtin_bit_cast(Text, bytes);
    return text.data;
}()]=])
    if(CMAKE_CXX_COMPILER_LOADED AND NOT DEFINED ALPHA_HAS_EMBED_TEXT)
        include(CheckCXXSourceCompiles)
        set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
        if(NOT CMAKE_CXX_STANDARD)
            set(CMAKE_CXX_STANDARD 23)
        endif()
        set(resource "__FILE__ limit(1)")
        string(CONFIGURE "constexpr auto& text = ${expression};" probe @ONLY)
        check_cxx_source_compiles("${probe}" ALPHA_HAS_EMBED_TEXT)
    endif()
    cmake_path(ABSOLUTE_PATH base BASE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}" NORMALIZE)
    file(RELATIVE_PATH relative "${base}" "${path}")
    if(ALPHA_HAS_EMBED_TEXT AND EXISTS "${path}" AND NOT relative MATCHES "[\"@\r\n\\\\]")
        # Compiler depfiles track changes without reconfiguring the project.
        set(resource "\"${relative}\"")
        string(CONFIGURE "${expression}" source @ONLY)
    else()
        set(source "")
    endif()
    set(${out} "${source}" PARENT_SCOPE)
endfunction()

function(alpha_game_scripts target generated directory)
    target_include_directories(${target} PRIVATE "${generated}")
    set(scripts "")
    if(NOT DEFINED ALPHA_GAME_LUA OR ALPHA_GAME_LUA)
        file(GLOB_RECURSE scripts CONFIGURE_DEPENDS RELATIVE "${directory}" "${directory}/*.lua")
    endif()
    list(LENGTH scripts script_count)
    if(script_count AND ALPHA_GAME_HOT_RELOAD AND NOT COMMAND psn00bsdk_add_cd_image)
        target_compile_definitions(${target} PRIVATE "$<$<CONFIG:Debug>:ALPHA_LIVE_LUA_DIR=\"${directory}\">")
    endif()
    set(embedded "#pragma once\n#include <cstring>\nnamespace Alpha::Engine::GameScripts {\n")
    file(RELATIVE_PATH prefix "${CMAKE_CURRENT_SOURCE_DIR}" "${directory}")
    if(NOT prefix STREQUAL "")
        string(APPEND prefix "/")
    endif()
    string(HEX "${prefix}" prefix)
    string(REGEX REPLACE "(..)" "\\\\x\\1" prefix "${prefix}")
    string(APPEND embedded "#if !ALPHA_PS1\ninline constexpr char sourcePrefix[] = \"${prefix}\";\n#endif\n")
    set(index "")
    set(used "")
    foreach(file IN LISTS scripts)
        set(path "${directory}/${file}")
        string(REGEX REPLACE "[.]lua$" "" id "${file}")
        string(MAKE_C_IDENTIFIER "${id}" id)
        if(id MATCHES "^(lookup|count|Script|entries|sourcePrefix)$")
            set(id "script_${id}")
        endif()
        if(id IN_LIST used)
            message(FATAL_ERROR "Ambiguous Lua source name ${file}")
        endif()
        list(APPEND used "${id}")
        string(HEX "${file}" key)
        string(REGEX REPLACE "(..)" "\\\\x\\1" key "${key}")
        string(APPEND index "    {\"${key}\", ${id}},\n")
        alpha_embed_text(data "${path}" "${generated}/Alpha/Engine")
        if(data)
            string(APPEND embedded "inline constexpr auto& ${id} = ${data};\n")
        else()
            set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${path}")
            file(READ "${path}" data HEX)
            string(REGEX REPLACE "(..)" "\\\\x\\1" data "${data}")
            string(APPEND embedded "inline constexpr char ${id}[] = \"${data}\";\n")
        endif()
    endforeach()
    string(APPEND embedded "inline constexpr unsigned count = ${script_count};\n"
        "struct Script { const char* name; const char* source; };\n"
        "inline constexpr Script entries[]{\n${index}    {}\n};\n"
        "inline Script lookup(const char* path, unsigned size) {\n"
        "    if (path) for (unsigned i = 0; i < count; ++i) {\n"
        "        const auto& item = entries[i];\n"
        "        if (std::strlen(item.name) == size && !std::memcmp(item.name, path, size)) return item;\n"
        "    }\n    return {};\n}\n"
        "inline Script lookup(const char* path) { return path ? lookup(path, std::strlen(path)) : Script{}; }\n"
        "}\n")
    file(CONFIGURE OUTPUT "${generated}/Alpha/Engine/GameScripts.hpp" CONTENT "${embedded}" @ONLY)
endfunction()
