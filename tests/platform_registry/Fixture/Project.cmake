include_guard(GLOBAL)
alpha_project_support(PROVIDER GCC TARGETS fixture-aarch64 fixture-x86_64 HOSTS linux-x86_64)

macro(alpha_fixture_project_toolchain id)
    alpha_target_get("${id}" TRIPLE fixture_driver)
endmacro()

macro(alpha_fixture_project_compiler id)
    list(APPEND fixture_builds "${id}")
endmacro()

macro(alpha_fixture_project_preset id)
    set(platform_cache "\"FIXTURE_TARGET\":\"${id}\",")
    set(build_targets ",\"targets\":[\"${GAME_NAME}Image\"]")
    set(run_tests ON)
endmacro()
