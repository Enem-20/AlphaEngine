#pragma once

#include <Alpha/Engine/GameObject.hpp>
#include <Alpha/Engine/RuntimeResources.hpp>
#if ALPHA_PACKED_GAME
#include <Alpha/Engine/detail/PackedHost.hpp>
#else
#include <Alpha/Engine/detail/DesktopHost.hpp>
#endif

namespace Alpha::Engine {
#if ALPHA_PACKED_GAME
using Config = GameConfig;
namespace detail { using RuntimeServices = PackedHost; }
#else
namespace detail { using RuntimeServices = DesktopHost; }
#endif

namespace detail {
#if __has_include(<filesystem>)
using RuntimePath = std::filesystem::path;
#else
using RuntimePath = const char*;
#endif
#if __has_include(<string>)
using RuntimeName = std::string;
#else
using RuntimeName = const char*;
#endif
}
}
