#pragma once
#include <Alpha/Contracts/RenderFrame.hpp>
#include <Alpha/Contracts/Graphics.hpp>

namespace Alpha::Engine::Render {
void initializeVideo();
Status present(const RenderFrame& frame, unsigned interval, Camera2D camera = {});
}
