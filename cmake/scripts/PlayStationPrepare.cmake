cmake_minimum_required(VERSION 3.28...3.30)
# Run on the host with source=libstdc++-v3 and isolated headers and work directories.
foreach(key IN ITEMS source headers work)
    if(NOT IS_ABSOLUTE "${${key}}")
        message(FATAL_ERROR "Expected an absolute path for ${key}")
    endif()
endforeach()
find_program(git_program NAMES git REQUIRED NO_CMAKE_FIND_ROOT_PATH)
string(RANDOM LENGTH 16 token)
set(stage "${work}/prepare-ps1-16.2-${token}")
file(MAKE_DIRECTORY "${stage}/headers/bits" "${stage}/work" "${headers}/bits")
function(prepare input output before after)
    file(READ "${source}/${input}" contents)
    string(SHA256 actual "${contents}")
    if(NOT actual STREQUAL before)
        message(FATAL_ERROR "Unexpected GCC 16.2.0 input: ${input}")
    endif()
    file(WRITE "${stage}/${output}" "${contents}")
    set("expected_${output}" "${after}" PARENT_SCOPE)
    set(files ${files} "${output}" PARENT_SCOPE)
endfunction()

set(files)
prepare(include/bits/fs_fwd.h headers/bits/fs_fwd.h
    46acd172da938437e3c00ce691638aeebc997090e411e93c6a0becaaae1d3365
    b0cbade035059e7b1adff733488c5b6939cb808d29afc66824ae0ad7e82d486b)
prepare(include/bits/fs_path.h headers/bits/fs_path.h
    cd4d494d16d55e192f1c97fc63492f90010013065e3b78d83a1ec2eb9f6edb07
    e2a2ba26a30cb6bb92a361220d196589c83fcd0188a62f62847e8415787c8f8c)
prepare(include/std/format headers/format
    5f6edbc4d6834665be5a713da7d4ed0fff2dcfa79db55892badc3306401f1e7a
    667ea6d4357cb0c80273a9ae6f4737a3789c18066655661b44f279f3e877e0c6)
prepare(include/std/system_error headers/system_error
    89e3dbb12002c2df7d64a17c9a1f2a0d2ceefe84a2388a47ef49d5d25a26c0f7
    08ff7215c89673302a326355f33eef6b68564d3e34d521175b21ecc878f9adb5)
prepare(src/c++17/fs_path.cc work/fs_path.cc
    c212ca51fb255d21e9037e57a18eeee2f932955be8c669034789c56268d2439c
    d8b86632cf8b78c38269df2d3d057176a1791f65b45859f12cbfd5862508cf58)
prepare(src/c++11/system_error.cc work/system_error.cc
    a131a5e8e7a716ecd6a6dfe354622fc9dd4a36f25c9e6aede8fe6a510a3c702c
    069bbd7eb82d18f0bcaae320a18505599af6f889f695fdff57ef2ab6c181a020)

execute_process(
    COMMAND "${CMAKE_COMMAND}" -E env --unset=GIT_DIR --unset=GIT_WORK_TREE
        "GIT_CEILING_DIRECTORIES=${work}" "${git_program}" -c core.autocrlf=false
        apply --no-index --whitespace=nowarn -p2 "${CMAKE_CURRENT_LIST_DIR}/PlayStation16.patch"
    WORKING_DIRECTORY "${stage}" COMMAND_ERROR_IS_FATAL ANY)
foreach(file IN LISTS files)
    file(SHA256 "${stage}/${file}" actual)
    if(NOT actual STREQUAL expected_${file})
        message(FATAL_ERROR "Unexpected PS1 output: ${file}")
    endif()
endforeach()
file(COPY "${stage}/headers/" DESTINATION "${headers}")
file(COPY "${stage}/work/" DESTINATION "${work}")
file(REMOVE_RECURSE "${stage}")
