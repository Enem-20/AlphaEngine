function(alpha_scene_systems root output optional result implementations)
    set(patterns "${root}/*System.hpp" "${root}/systems/*System.hpp")
    if(optional)
        list(APPEND patterns "${root}/systems/optional/*System.hpp")
    endif()
    file(GLOB headers CONFIGURE_DEPENDS RELATIVE "${root}" ${patterns})
    list(TRANSFORM patterns REPLACE "[.]hpp$" ".cpp")
    file(GLOB sources CONFIGURE_DEPENDS ${patterns})
    set(includes "")
    set(systems "")
    set(files "")
    foreach(header IN LISTS headers)
        cmake_path(GET header STEM LAST_ONLY name)
        if(NOT name MATCHES "^[A-Za-z_][A-Za-z0-9_]*System$" OR name IN_LIST systems)
            message(FATAL_ERROR "Expected a unique Gameplay system name in ${header}")
        endif()
        list(APPEND systems "${name}")
        cmake_path(REPLACE_EXTENSION header LAST_ONLY ".cpp" OUTPUT_VARIABLE source)
        if("${root}/${source}" IN_LIST sources)
            list(APPEND files "${root}/${source}")
        endif()
        string(APPEND includes "#include \"${header}\"\n")
    endforeach()
    # Only opt in generated, skinned rigs. Plain clip libraries remain independent.
    file(GLOB animations CONFIGURE_DEPENDS RELATIVE "${root}" "${root}/animations/*.hpp")
    file(GLOB compiled RELATIVE "${output}/import" "${output}/import/animations/*.hpp")
    list(APPEND animations ${compiled})
    list(REMOVE_DUPLICATES animations)
    set(actors "")
    foreach(header IN LISTS animations)
        cmake_path(GET header STEM LAST_ONLY id)
        if(NOT id MATCHES "^[A-Za-z0-9_]+$")
            continue()
        endif()
        if(header IN_LIST compiled)
            set(header "import/${header}")
            set(input "${output}/${header}")
        else()
            set(input "${root}/${header}")
        endif()
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${input}")
        file(STRINGS "${input}" marker LIMIT_INPUT 96 REGEX "^// AlphaEngine character v1$")
        if(marker)
            string(APPEND includes "#include \"${header}\"\n")
            string(APPEND actors "GameAnimations::Rig_${id}::actor,\n")
        endif()
    endforeach()
    if(actors)
        string(APPEND includes "#include <Scenes.hpp>\nnamespace Gameplay {\n"
            "struct CharacterAnimationSystem {\n"
            "    static constexpr auto phase = Alpha::Engine::Game::Phase::Animation;\n"
            "    Alpha::Engine::Animation::Actors<Scenes> actors;\n"
            "    Alpha::Engine::Status update(Alpha::Engine::Runtime& runtime, Scenes& scenes, float dt) {\n"
            "        static constexpr Alpha::Engine::Animation::Character catalog[]{\n${actors}        };\n"
            "        return actors.update(runtime, scenes, dt, catalog);\n    }\n};\n}\n")
        list(APPEND systems CharacterAnimationSystem)
    endif()
    file(GLOB worlds CONFIGURE_DEPENDS RELATIVE "${root}" "${root}/worlds/*.hpp")
    set(stream_assets false)
    set(definitions "")
    set(world_headers "")
    set(membership "")
    foreach(header IN LISTS worlds)
        cmake_path(GET header STEM LAST_ONLY id)
        if(NOT id MATCHES "^[A-Za-z_][A-Za-z0-9_]*$")
            continue()
        endif()
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${root}/${header}")
        file(STRINGS "${root}/${header}" marker LIMIT_INPUT 96 REGEX "^// AlphaEngine world v1$")
        if(marker)
            string(APPEND includes "#include \"${header}\"\n")
            set(ns "Worlds::${id}::")
            string(APPEND world_headers "#include \"${header}\"\n")
            string(APPEND membership "    if (!std::strcmp(scene, ${ns}scene)) return ${ns}managed;\n")
            file(STRINGS "${root}/${header}" asset_marker LIMIT_INPUT 96 REGEX "^// AlphaEngine world assets v1$")
            set(plan ",nullptr")
            if(asset_marker)
                set(plan ",&${ns}assets")
                set(stream_assets true)
            endif()
            file(STRINGS "${root}/${header}" observer_marker LIMIT_INPUT 160 REGEX "^// AlphaEngine world interests v1$")
            if(observer_marker)
                string(APPEND plan ",${ns}interests,${ns}stateBudget")
            endif()
            string(APPEND definitions "            {${ns}scene,${ns}regions,${ns}managed,${ns}offsets,${ns}fallback,${ns}focusId,${ns}budget,${ns}flat${plan}},\n")
        endif()
    endforeach()
    set(membership_header "#pragma once\n")
    if(membership)
        string(APPEND membership_header "#define ALPHA_WORLD_OBJECTS 1\n#include <Alpha/Engine/WorldObjects.hpp>\n${world_headers}"
            "#include <Alpha/Engine/SceneWorld.hpp>\nnamespace Gameplay::Worlds {\n"
            "inline constexpr bool streamAssets = ${stream_assets};\n"
            "inline constexpr Alpha::Engine::WorldDefinition catalog[]{\n${definitions}        };\n"
            "inline std::span<const unsigned> members(const char* scene) {\n${membership}    return {};\n}\n}\n")
    endif()
    file(CONFIGURE OUTPUT "${output}/WorldMembership.hpp" CONTENT "${membership_header}" @ONLY)
    if(definitions)
        set(ALPHA_GAME_WORLDS ON PARENT_SCOPE)
        string(APPEND includes "#include <Scenes.hpp>\n#include <Alpha/Engine/SceneWorld.hpp>\nnamespace Gameplay {\n"
            "struct WorldStreamingSystem {\n"
            "    static constexpr auto phase = Alpha::Engine::Game::Phase::Input;\n"
            "    Alpha::Engine::Status update(Alpha::Engine::Runtime& runtime, Scenes& scenes, float dt) {\n"
            "        return scenes.world.update(runtime,scenes,Worlds::catalog,dt);\n    }\n};\n}\n")
        list(PREPEND systems WorldStreamingSystem)
    endif()
    list(JOIN systems ", " types)
    list(LENGTH systems count)
    file(GLOB audio_mixer CONFIGURE_DEPENDS "${root}/../assets/audio/main.mix")
    set(with_mixer false)
    if(audio_mixer)
        set(with_mixer true)
    endif()
    set(audio_types "${types}")
    if(audio_types)
        string(APPEND audio_types ", ")
    endif()
    string(APPEND audio_types "SpatialAudioSystem")
    math(EXPR audio_count "${count}+1")
    set(registry "
#if ALPHA_SCENE_AUDIO || ALPHA_EDITOR
#include <Scenes.hpp>
#include <Alpha/Engine/SpatialAudio.hpp>
#define ALPHA_SCENE_BASE_SYSTEMS ${audio_count}
namespace Gameplay {
struct SpatialAudioSystem {
    static constexpr auto phase = Alpha::Engine::Game::Phase::Rendering;
    Alpha::Engine::SpatialAudio<Scenes,${with_mixer}> audio;
    Alpha::Engine::Status update(Alpha::Engine::Runtime& runtime, Scenes& scenes, float dt) {
        return audio.update(runtime,scenes,dt);
    }
};
using BaseGameSystems = Alpha::Engine::Game::SystemRegistry<${audio_types}>;
}
#else
#define ALPHA_SCENE_BASE_SYSTEMS ${count}
namespace Gameplay {
using BaseGameSystems = Alpha::Engine::Game::SystemRegistry<${types}>;
}
#endif
#if ALPHA_SCENE_NPCS || ALPHA_EDITOR
#define ALPHA_SCENE_SYSTEMS (ALPHA_SCENE_BASE_SYSTEMS + 1)
#include <Scenes.hpp>
#include <Alpha/Engine/NpcSystem.hpp>
namespace Gameplay {
struct NpcSimulationSystem {
    static constexpr auto phase = Alpha::Engine::Game::Phase::Simulation;
    Alpha::Engine::AI::NpcSystem<> agents;
    Alpha::Engine::Status update(Alpha::Engine::Runtime& runtime, Scenes& scenes, float dt) {
        return agents.update(runtime, scenes, dt);
    }
};
using GameSystems = BaseGameSystems::Prepend<NpcSimulationSystem>;
}
#else
#define ALPHA_SCENE_SYSTEMS ALPHA_SCENE_BASE_SYSTEMS
namespace Gameplay { using GameSystems = BaseGameSystems; }
#endif")
    set(${result} "${count}" PARENT_SCOPE)
    set(${implementations} "${files}" PARENT_SCOPE)
    file(CONFIGURE OUTPUT "${output}/GameSystems.hpp" CONTENT
        "#pragma once\n#include <Alpha/Engine/SceneApplication.hpp>\n${includes}\n${registry}\n" @ONLY)
endfunction()

function(alpha_attach_game_sources target)
    if(NOT ARGN)
        return()
    endif()
    if(NOT (COMMAND psn00bsdk_add_cd_image AND ALPHA_PS1_COMPACT))
        target_sources(${target} PRIVATE ${ARGN})
        return()
    endif()
    set(entry "${CMAKE_CURRENT_SOURCE_DIR}/src/main.cpp")
    set(packed "${CMAKE_CURRENT_BINARY_DIR}/scene-code/PackedGame.cpp")
    set(includes "")
    foreach(source IN LISTS ARGN entry)
        string(APPEND includes "#include \"${source}\"\n")
    endforeach()
    file(CONFIGURE OUTPUT "${packed}" CONTENT "${includes}" @ONLY)
    get_property(options SOURCE "${entry}" PROPERTY COMPILE_OPTIONS)
    set_property(SOURCE "${packed}" PROPERTY COMPILE_OPTIONS "${options}")
    set_property(SOURCE "${entry}" PROPERTY HEADER_FILE_ONLY ON)
    target_sources(${target} PRIVATE "${packed}")
endfunction()
