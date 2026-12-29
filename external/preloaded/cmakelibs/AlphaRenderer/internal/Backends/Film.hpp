#pragma once

#include "RenderTypes.hpp"

namespace Alpha::Engine::Render {
enum class FilmStage { Depth, Ambient, Threshold, Blur, Resolve, Combine, Reflect, Grade, Count };
ProgramPtr filmProgram(FilmStage stage, std::uint64_t version);
}
