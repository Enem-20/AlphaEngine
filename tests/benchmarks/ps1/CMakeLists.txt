alpha_add_game(AlphaMeshBench)
option(ALPHA_BENCH_TEXTURED "Texture every triangle in the PS1 mesh benchmark" OFF)
target_compile_definitions(AlphaMeshBench PRIVATE ALPHA_BENCH_TEXTURED=$<BOOL:${ALPHA_BENCH_TEXTURED}>)
