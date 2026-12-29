#pragma once

#include <Alpha/Engine/Launch.hpp>
#include <functional>

namespace Editor {
// The launcher owns its runtime only until a project is ready. The preparation
// callback runs off the UI thread and finishes before the editor runtime starts.
Alpha::Engine::Result<bool> launchProjects(const char* executable, Alpha::Engine::Game::Launch options,
                                           const std::function<bool(const std::filesystem::path&)>& prepare);
} // namespace Editor
