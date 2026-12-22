cmake_minimum_required(VERSION 3.30)

get_filename_component(root
    "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)

include(
    "${root}/cmake/toolchains/GCC/Capabilities.cmake")

set(ENV{WINEPREFIX} "$ENV{HOME}/.wine-alphaengine")
set(ENV{WINEDEBUG} "-all")

find_program(wine_tool NAMES wine wine64 REQUIRED)

set(native
    "$ENV{HOME}/.cache/alphaengine/toolchains/v2/1915d8fe00e523080e0a060b8e89f614182df6ee5c8e79c0dd6f85ce88ed9f7a/install")

set(mingw
    "$ENV{HOME}/.cache/alphaengine/toolchains/v2/63e3e3a3925a5c587690bfceeb2294e810d233e31eab84ff977d5c18cac8026d/install")

set(work
    "${root}/build/validation/gcc-capabilities")

file(MAKE_DIRECTORY "${work}")

file(WRITE "${work}/results.csv"
    "host,target,mode,status\n")

set(passed 0)
set(failed 0)

foreach(host IN ITEMS linux windows)

    foreach(target IN ITEMS linux windows ps1)

        set(launcher)
        set(suffix "")

        if(host STREQUAL "windows")

            set(launcher LAUNCHER "${wine_tool}")
            set(suffix ".exe")

            set(prefix
                "${root}/build/tools/lto/windows-${target}/install")

        elseif(target STREQUAL "linux")

            set(prefix "${native}")

        elseif(target STREQUAL "windows")

            set(prefix "${mingw}")

        else()

            set(prefix
                "${root}/build/tools/lto/linux-ps1/install")

        endif()

        if(target STREQUAL "linux")
            set(triple x86_64-pc-linux-gnu)
        elseif(target STREQUAL "windows")
            set(triple x86_64-w64-mingw32)
        else()
            set(triple mipsel-none-elf)
        endif()

        set(compiler
            "${prefix}/bin/${triple}-g++${suffix}")

        if(NOT EXISTS "${compiler}")
            set(compiler "${prefix}/bin/g++${suffix}")
        endif()

        foreach(mode IN ITEMS SLIM FAT FAT-NOLTO)

            set(name "${host}-${target}-${mode}")

            message(STATUS "===== ${name} =====")

            alpha_gcc_probe_lto(valid
                COMPILER "${compiler}"
                WORK "${work}/${name}"
                MODE "${mode}"
                ${launcher}
            )

            if(valid)

                math(EXPR passed "${passed} + 1")

                file(APPEND "${work}/results.csv"
                    "${host},${target},${mode},PASS\n")

            else()

                math(EXPR failed "${failed} + 1")

                file(APPEND "${work}/results.csv"
                    "${host},${target},${mode},FAIL\n")

                message(STATUS
                    "Probe failed: ${work}/${name}/probe.log")

            endif()

        endforeach()

    endforeach()

endforeach()

file(READ "${work}/results.csv" results)

message(STATUS "\n${results}")
message(STATUS "PASSED: ${passed}")
message(STATUS "FAILED: ${failed}")

if(NOT passed EQUAL 18 OR NOT failed EQUAL 0)
    message(FATAL_ERROR "GCC capability matrix failed")
endif()

message(STATUS "===== GCC CAPABILITIES: PASS =====")
