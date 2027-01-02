# Stage the same runtime, typed scene and archive as the other console.
# Only hardware-dependent services and bounded cartridge storage live in the backend.
function(alpha_md_headers root)
    set(sdk "${root}/Alpha/Engine")
    foreach(contract Event Result Transform Reflection ResourceHandle)
        configure_file("src/contracts/${contract}.hpp" "${root}/Alpha/Contracts/${contract}.hpp" COPYONLY)
    endforeach()
    foreach(header IN ITEMS
            core/Runtime core/Shared core/GameInput core/TextStream core/Sequence core/SimulationRandom core/AudioTransition core/Cinematic core/detail/RuntimeServices
            core/detail/RuntimeAccess core/detail/GameBuffer modules/detail/ModuleEntry
            physics/PortablePhysics physics/PortableContact physics/PhysicsScalar
            resources/detail/GameArenas scene/FixedScene scene/SystemOrder scene/ComponentSystems scene/Archetype scene/SourceIndex
            scene/ObjectRef scene/ComponentRef
            scene/detail/TypedScene scene/detail/ObjectCreations scripting/FixedScript
            scripting/detail/ScriptReflection serialization/FixedArchive serialization/FixedSceneSave
            serialization/SaveExtension serialization/detail/FixedBytes serialization/detail/FixedSchema
            serialization/detail/RecordReflection)
        string(REGEX REPLACE "^[^/]+/(.*)$" "\\1" stripped "${header}")
        configure_file("src/engine/${header}.hpp" "${sdk}/${stripped}.hpp" COPYONLY)
    endforeach()
    include("${PROJECT_SOURCE_DIR}/src/engine/serialization/FixedFields.cmake")
    alpha_fixed_fields("${sdk}/detail")
endfunction()
