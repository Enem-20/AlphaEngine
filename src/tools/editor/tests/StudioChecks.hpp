#pragma once
#include <Alpha/Engine/Runtime.hpp>
#include <filesystem>
namespace Editor {
class Surface;
Alpha::Engine::Status checkStudios(const std::filesystem::path& root, Surface& ui, Alpha::Engine::Runtime& runtime);
}
