#pragma once

#include "RenderTypes.hpp"

namespace Alpha::Engine::Render {
enum class FilmStage { Depth, Ambient, Threshold, Blur, Resolve, Combine, Count };
ProgramPtr filmProgram(FilmStage stage, std::uint64_t version);
}
