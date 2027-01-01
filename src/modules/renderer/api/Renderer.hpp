#pragma once

#include <Alpha/Engine/Module.hpp>
#include <Alpha/Engine/Material.hpp>
#include <Alpha/Contracts/Window.hpp>
#include <string_view>

using Compare = Alpha::Engine::Compare;
using StencilOp = Alpha::Engine::StencilOp;
using CullMode = Alpha::Engine::CullMode;

using Key = Alpha::Engine::Key;

namespace Input {
bool isKeyPressed(const Alpha::Engine::NativeContext& context, Key key) noexcept;
bool isKeyDown(const Alpha::Engine::NativeContext& context, Key key) noexcept;
}

namespace Renderer {
std::string_view backend(const Alpha::Engine::NativeContext& context) noexcept;
std::uint64_t presentedFrames(const Alpha::Engine::NativeContext& context) noexcept;
std::uint32_t activeMsaaSamples(const Alpha::Engine::NativeContext& context) noexcept;
std::uint64_t maxMaterialBytes(const Alpha::Engine::NativeContext& context) noexcept;
std::uint64_t maxMaterialTextures(const Alpha::Engine::NativeContext& context) noexcept;
std::uint32_t maxIndexedTextures(const Alpha::Engine::NativeContext& context) noexcept;
}
