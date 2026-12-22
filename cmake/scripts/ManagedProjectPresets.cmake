include_guard(GLOBAL)
include("${CMAKE_CURRENT_LIST_DIR}/../platforms/Registry.cmake")

function(alpha_configure_managed_project_presets project_root)
    set(preset_file "${project_root}/CMakePresets.json")

    file(READ "${preset_file}" presets)
    alpha_target_list(targets)
    foreach(target IN LISTS targets)
        alpha_target_get("${target}" PRESET leaf)
        set(managed_${target} "${target}")
        set(managed_${leaf} "${target}")
    endforeach()

    string(JSON count LENGTH "${presets}" configurePresets)
    math(EXPR last "${count} - 1")

    foreach(index RANGE 0 ${last})
        string(JSON preset GET
            "${presets}" configurePresets ${index})

        string(JSON name GET "${preset}" name)

        # Configuration-specific presets inherit the parent toolchain.
        if(NOT DEFINED managed_${name})
            continue()
        endif()
        set(target "${managed_${name}}")

        string(JSON vars ERROR_VARIABLE error
            GET "${preset}" cacheVariables)

        if(error)
            set(vars "{}")
        endif()

        string(JSON hook ERROR_VARIABLE no_hook GET "${vars}" CMAKE_PROJECT_INCLUDE_BEFORE)
        foreach(key IN ITEMS
            CMAKE_C_COMPILER
            CMAKE_CXX_COMPILER
            CMAKE_PROJECT_INCLUDE_BEFORE
            ALPHA_PS1_GXX
            ALPHA_PS1_STDLIB
            ALPHA_CROSS_ROOT
        )
            string(JSON unused ERROR_VARIABLE missing
                GET "${vars}" "${key}")

            if(NOT missing)
                string(JSON vars REMOVE "${vars}" "${key}")
            endif()
        endforeach()

        string(JSON vars SET "${vars}"
            ALPHA_MANAGED_TARGET "\"${target}\"")

        string(JSON vars SET "${vars}"
            ALPHA_USE_PREBUILT_TOOLCHAINS true)

        string(JSON vars SET "${vars}"
            ALPHA_TOOLCHAIN_V2_OFFLINE false)

        if(NOT no_hook)
            string(JSON vars SET "${vars}" CMAKE_PROJECT_INCLUDE_BEFORE
                [=["${sourceDir}/cmake/ManagedToolchain.cmake"]=])
        else()
            string(JSON preset SET "${preset}" toolchainFile
                [=["${sourceDir}/cmake/ManagedToolchain.cmake"]=])
        endif()

        string(JSON preset SET "${preset}"
            cacheVariables "${vars}")

        string(JSON presets SET "${presets}"
            configurePresets ${index} "${preset}")

        message(STATUS
            "Managed project preset: ${name} -> ${target}")
    endforeach()

    file(WRITE "${preset_file}" "${presets}\n")
endfunction()
