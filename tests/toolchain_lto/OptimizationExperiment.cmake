include_guard(GLOBAL)

message(STATUS "Alpha optimization experiment: LOADED")

function(alpha_experiment_apply_directory directory)

    get_property(_targets
        DIRECTORY "${directory}"
        PROPERTY BUILDSYSTEM_TARGETS)

    foreach(_target IN LISTS _targets)

        get_target_property(_type "${_target}" TYPE)

        if(_type MATCHES "^(EXECUTABLE|STATIC_LIBRARY|SHARED_LIBRARY|MODULE_LIBRARY|OBJECT_LIBRARY)$")

            alpha_apply_optimization("${_target}")

            set_property(GLOBAL APPEND PROPERTY
                ALPHA_EXPERIMENT_TARGETS "${_target}")

        endif()

    endforeach()

    get_property(_children
        DIRECTORY "${directory}"
        PROPERTY SUBDIRECTORIES)

    foreach(_child IN LISTS _children)
        alpha_experiment_apply_directory("${_child}")
    endforeach()

endfunction()

function(alpha_experiment_finalize)

    message(STATUS "Alpha optimization experiment: FINALIZING")

    include("${CMAKE_SOURCE_DIR}/cmake/Optimization.cmake")

    include("${CMAKE_SOURCE_DIR}/cmake/PlayStationOptimization.cmake")

    alpha_ps1_release_sdk_optimization()

    alpha_experiment_apply_directory("${CMAKE_SOURCE_DIR}")

    get_property(_targets GLOBAL PROPERTY ALPHA_EXPERIMENT_TARGETS)

    list(LENGTH _targets _count)

    if(_count EQUAL 0)
        message(FATAL_ERROR "Optimization experiment found no targets")
    endif()

    message(STATUS "Alpha optimization targets: ${_count}")
    message(STATUS "Alpha optimization experiment: PASS")

endfunction()

cmake_language(DEFER
    DIRECTORY "${CMAKE_SOURCE_DIR}"
    CALL alpha_experiment_finalize)
