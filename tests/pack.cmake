cmake_minimum_required(VERSION 3.28...3.30)
set(root "${CMAKE_CURRENT_BINARY_DIR}/${CASE}-fixture")
file(REMOVE_RECURSE "${root}")
file(MAKE_DIRECTORY "${root}/assets")
function(run)
    execute_process(COMMAND ${ARGN} WORKING_DIRECTORY "${root}" COMMAND_ERROR_IS_FATAL ANY TIMEOUT 45)
endfunction()
function(reject)
    execute_process(COMMAND "${PACK}" assets assets.pak ${header} WORKING_DIRECTORY "${root}"
        RESULT_VARIABLE result ERROR_QUIET TIMEOUT 30)
    file(SHA256 "${root}/assets.pak" actual)
    if(NOT result EQUAL 1 OR NOT actual STREQUAL original)
        message(FATAL_ERROR "Bad input accepted or damaged archive")
    endif()
    if(header)
        file(SHA256 "${root}/${header}" current)
        if(NOT current STREQUAL previous)
            message(FATAL_ERROR "Bad input changed bindings")
        endif()
    endif()
endfunction()
set(files "${root}/assets")
if(CASE STREQUAL "terrain_pack" OR CASE STREQUAL "packed_materials")
    # A deliberately truncated old version will block packing if retained.
    # Only a proven-unused sibling may be skipped, including its LOD files.
    set(terrain "${root}/terrain-check")
    set(active "models/terrain/5ed8c6b5e4793a64_aaaaaaaaaaaaaaaa")
    set(old "models/terrain/5ed8c6b5e4793a64_bbbbbbbbbbbbbbbb")
    file(WRITE "${terrain}/assets/terrain/Map.terrain.json" "{}")
    file(WRITE "${terrain}/assets/scenes/Active.json" "{\"model\":\"${active}/0_0_ground0.amesh\"}")
    file(WRITE "${terrain}/assets/${active}/marker" "active")
    file(WRITE "${terrain}/assets/${old}/0_0_ground0_d.amesh" "AMO1")
    function(terrain_check retain)
        execute_process(COMMAND "${PACK}" assets test.pak --ps1 --omit-sources --terrain-project .
            WORKING_DIRECTORY "${terrain}" RESULT_VARIABLE result ERROR_VARIABLE reason TIMEOUT 15)
        if(retain AND (NOT result EQUAL 1 OR NOT reason MATCHES "Incomplete model header"))
            message(FATAL_ERROR "Referenced terrain omitted: ${reason}")
        elseif(NOT retain AND NOT result EQUAL 0)
            message(FATAL_ERROR "Stale terrain included: ${reason}")
        endif()
    endfunction()
    terrain_check(FALSE)
    foreach(ref IN ITEMS assets/scenes/Other.json assets/origins/Camp.origin.json src/Level.cpp scripts/World.lua)
        file(WRITE "${terrain}/${ref}" "{\"mesh\":\"${old}/0_0_ground0.amesh\"}")
        terrain_check(TRUE)
        file(REMOVE "${terrain}/${ref}")
    endforeach()
    file(WRITE "${terrain}/src/Level.cpp" "path = \"models/terrain/\" + version")
    terrain_check(TRUE)
    file(REMOVE "${terrain}/src/Level.cpp")
    file(TOUCH "${terrain}/assets/terrain.keep")
    terrain_check(TRUE)
    file(REMOVE "${terrain}/assets/terrain.keep" "${terrain}/assets/scenes/Active.json")
    terrain_check(TRUE)
    if(CASE STREQUAL "terrain_pack")
        file(REMOVE_RECURSE "${root}")
        return()
    endif()
endif()
if(CASE STREQUAL "asset_pack")
    execute_process(COMMAND "${READER}" fixture WORKING_DIRECTORY "${files}" COMMAND_ERROR_IS_FATAL ANY)
    run("${PACK}" assets assets.pak)
    file(WRITE "${root}/test.exe" "standalone")
    file(WRITE "${root}/test.map" "unrelated R 80010000 c\n")
    run("${PACK}" --ps1-location test.exe test.map assets.pak layout.h optional.exe)
    execute_process(COMMAND "${PACK}" --require-ps1-location test.exe test.map assets.pak layout.h required.exe
        WORKING_DIRECTORY "${root}" RESULT_VARIABLE rc ERROR_VARIABLE diagnostic)
    if(NOT rc EQUAL 1 OR NOT diagnostic MATCHES "Missing PS1 archive location symbol" OR EXISTS "${root}/required.exe")
        message(FATAL_ERROR "Required archive location was not enforced")
    endif()
    run("${READER}" corrupt)
    run("${READER}" "${root}/assets.pak" "${root}/broken.pak" "${root}/short.pak" "${root}/bad-index.pak")
else()
    set(header GameMaterials.hpp)
    file(COPY "${CMAKE_CURRENT_LIST_DIR}/scene_materials/" DESTINATION "${files}")
    set(materials "${files}/materials")
    foreach(name IN ITEMS gem.mat crystal.mat shimmer.mat crystal.png)
        file(COPY "${CMAKE_CURRENT_LIST_DIR}/../src/examples/AlphaDemo/assets/materials/${name}" DESTINATION "${materials}")
    endforeach()
    set(sample "${materials}/nested.MAT")
    file(WRITE "${sample}" [=[{"shader":"shaders/test","component":"Wind","state":{"pass":"incrementWrap","colorMask":15,"depthWrite":false},"parameters":{"rows":[[1,0],[0,1]],"map":"a.png","count":2,"color":[0,0,0,1]}}]=])
    set(points "v 0 0 0\nv 2 0 0\nv 2 2 0\nv 1 1 0\nv 0 2 0\n")
    file(WRITE "${files}/concave.obj" "${points}vt .5 .25\nvn 0 0 2\nf -5/1/1 -4//1 -3//1 -2//1 -1//1\n")
    file(WRITE "${files}/slope.fbx" [=[; FBX 7.4.0 project file
FBXHeaderExtension: {
    FBXHeaderVersion: 1003
    FBXVersion: 7400
}
Objects: {
    Geometry: 1, "Geometry::Slope", "Mesh" {
        Vertices: *9 { a: 0,0,0, 1,0,1, 0,1,0 }
        PolygonVertexIndex: *3 { a: 0,1,-3 }
    }
    Model: 2, "Model::Slope", "Mesh" {
        Properties70: {
            P: "Lcl Translation", "Lcl Translation", "", "A",3,2,1
        }
    }
}
Connections: {
    C: "OO",1,2
    C: "OO",2,0
}
]=])
    file(MAKE_DIRECTORY "${files}/scenes")
    file(WRITE "${files}/scenes.json" [=[{"scenes":["scenes/Start.json","scenes/Next.json"]}]=])
    file(WRITE "${files}/scenes/Start.json" [=[{"objects":[
        {"material":"materials/plain.mat","components":[{"material":"materials/crystal.mat"}]},
        {"material":"materials/paint.mat"},{"material":"materials/crystal.mat"}
    ]}]=])
    file(WRITE "${files}/scenes/Next.json" [=[{"objects":[{"material":"materials/star.mat"}]}]=])
    file(WRITE "${materials}/star.mat" [=[{"texture":"materials/star.material.json"}]=])
    file(WRITE "${materials}/rows.material.json" [=[{"palette":{"a":"#f80000","b":"#00f800","c":null},
        "pixels":["abcabca","bcabcab","cabcabc"]}]=])
    run("${PACK}" assets assets.pak "${header}")
    run("${PACK}" assets compact.pak Compact.hpp --ps1 --omit-sources)
    run("${PACK}" assets no-header.pak --ps1 --omit-sources)
    file(WRITE "${root}/multiplayer/scenes/Start.json" [=[{"objects":[
        {"components":[{"type":"NetworkPrefab"}],"name":"Template"},
        {"components":[{"type":"Health"},{"type":"NetworkIdentity"},{"type":"NetworkAnimator"},{"type":"NetworkSession"},{"type":"NetworkTransform"},{"type":"NetworkPrediction"}],"name":"NetworkDoor"},
        {"parent":17,"name":"TemplateGrandChild"},
        {"parent":1,"id":17,"name":"TemplateChild","components":[{"type":"Lua/child.lua"}]},
        {"parent":2,"name":"DoorHandle"}
    ]}]=])
    run("${PACK}" multiplayer online.pak)
    run("${PACK}" multiplayer local.pak --local-scenes)
    file(STRINGS "${root}/online.pak" original_scene REGEX "NetworkIdentity")
    file(STRINGS "${root}/local.pak" local_scene REGEX "NetworkDoor")
    if(NOT original_scene OR NOT local_scene MATCHES "Health" OR NOT local_scene MATCHES "\"id\":2" OR
       NOT local_scene MATCHES "DoorHandle" OR NOT local_scene MATCHES "\"id\":5" OR
       local_scene MATCHES "Template|Network(Identity|Animator|Session|Transform|Prefab|Prediction)")
        message(FATAL_ERROR "Console scene metadata filter failed")
    endif()
    run("${CMAKE_COMMAND}" -E compare_files compact.pak no-header.pak)
    run("${READER}" materials)
    run("${READER}" rows "${root}/compact.pak")
    run("${CMAKE_COMMAND}" -E compare_files "${header}" Compact.hpp)
    file(MAKE_DIRECTORY "${root}/graph/materials")
    file(WRITE "${root}/graph/materials/Mix.mat" [=[{"shader":"shaders/Mix.slang"}]=])
    file(WRITE "${root}/graph/materials/Mix.mat.ps1.json" [=[{"r":0.75,"b":0.25}]=])
    run("${PACK}" graph graph-pc.pak Desktop.hpp)
    run("${PACK}" graph graph-ps1.pak Console.hpp --ps1 --omit-sources)
    file(READ "${root}/Desktop.hpp" desktop)
    file(READ "${root}/Console.hpp" console)
    if(NOT desktop MATCHES "m[.]shader =" OR console MATCHES "m[.]shader =" OR
       NOT console MATCHES "m[.]r = 0[.]75f" OR NOT console MATCHES "m[.]b = 0[.]25f")
        message(FATAL_ERROR "Shader Graph material fallback selected for wrong target")
    endif()
    file(RENAME "${root}/graph/materials/Mix.mat.ps1.json" "${root}/graph/materials/Mix.mat")
    run("${PACK}" graph graph-fixed.pak Fixed.hpp --ps1 --omit-sources)
    run("${CMAKE_COMMAND}" -E compare_files Fixed.hpp Console.hpp)
    run("${CMAKE_COMMAND}" -E compare_files graph-fixed.pak graph-ps1.pak)
    file(SHA256 "${root}/${header}" previous)
    file(SHA256 "${root}/assets.pak" saved_archive)
    file(MAKE_DIRECTORY "${root}/invalid-output")
    file(COPY_FILE "${materials}/crystal.png" "${files}/new.png")
    foreach(pair IN ITEMS "invalid-output|${header}" "assets.pak|invalid-output" "assets.pak|./assets.pak")
        string(REPLACE "|" ";" outputs "${pair}")
        execute_process(COMMAND "${PACK}" assets ${outputs} WORKING_DIRECTORY "${root}"
            RESULT_VARIABLE result ERROR_VARIABLE error)
        file(SHA256 "${root}/assets.pak" actual_archive)
        file(SHA256 "${root}/${header}" actual_header)
        if(NOT result EQUAL 1 OR NOT actual_archive STREQUAL saved_archive OR NOT actual_header STREQUAL previous
           OR (pair MATCHES "invalid-output" AND NOT error MATCHES "invalid-output"))
            message(FATAL_ERROR "Damaged output pair or incorrect diagnostic: ${pair} ${error}")
        endif()
    endforeach()
    file(REMOVE "${files}/new.png")
    file(READ "${root}/${header}" generated)
    foreach(needle IN ITEMS "operator()<5, 9>" "setFloat(" "setVec2(" "setBool(" "setInt(" "setRow("
            "setTexture(" "setVec4(" IncrementWrap LessEqual "m.variants.push_back(" "m.components.push_back(")
        string(FIND "${generated}" "${needle}" pos)
        if(pos LESS 0)
            message(FATAL_ERROR "Missing binding ${needle}")
        endif()
    endforeach()
endif()
file(SHA256 "${root}/assets.pak" original)
run("${PACK}" assets assets.pak ${header})
file(SHA256 "${root}/assets.pak" again)
if(NOT original STREQUAL again)
    message(FATAL_ERROR "Non-deterministic archive")
endif()
if(CASE STREQUAL "asset_pack")
    set(conflict "${files}/media/test.amaterial")
    file(TOUCH "${conflict}")
    reject()
    file(REMOVE "${conflict}")
    file(MAKE_DIRECTORY "${conflict}")
    reject()
    file(MAKE_DIRECTORY "${conflict}/nested")
    file(TOUCH "${conflict}/nested/item")
    reject()
    file(RENAME "${conflict}" "${files}/media/other")
    file(WRITE "${files}/media/test.material.json" "{}")
    reject()
else()
    foreach(bad IN ITEMS "f 0 1 2" "f 1 2 6" "f 1/1 2 3" "f 1 2 1" "f 1 2" "v nan 1 2\nf 1 2 6")
        file(WRITE "${files}/concave.obj" "${points}${bad}")
        reject()
    endforeach()
    file(REMOVE "${files}/concave.obj")
    file(WRITE "${files}/slope.fbx" "truncated")
    reject()
    file(REMOVE "${files}/slope.fbx")
    file(WRITE "${files}/broken.amesh" "AMO1")
    reject()
    file(REMOVE "${files}/broken.amesh")
    foreach(bad IN ITEMS [=[{"r":1.2}]=] [=[{"shader":"../outside"}]=] [=[{"filter":"bad"}]=] [=[{"blend":"bad"}]=]
            [=[{"components":["X"]}]=] [=[{"component":"A","components":["B"],"shader":"x"}]=]
            [=[{"variants":[{"shader":"x","requires":["vulkan","opengl"]}]}]=] [=[{"texture":"missing.png"}]=]
            [=[{"texture":"/absolute"}]=] [=[{"r":1,"r":0}]=] [=[{"state":{"colorMask":16}}]=]
            [=[{"parameters":{"gain":1e999}}]=] [=[{"parameters":{"data":[[0,1],[2]]}}]=]
            [=[{"parameters":{"bad name":4}}]=] [=[{"a":true}]=] [=[{"unknown":true}]=])
        file(WRITE "${sample}" "${bad}")
        reject()
    endforeach()
    file(REMOVE "${sample}")
    file(WRITE "${materials}/crystal.png" "invalid png")
    reject()
endif()
file(REMOVE_RECURSE "${root}")
