#pragma once

#include <concepts>
#include <cstddef>
#if __has_include(<filesystem>)
#include <filesystem>
#endif
#include <type_traits>
#include <utility>
#if !ALPHA_MEGADRIVE
#include <Alpha/Engine/GameObject.hpp>
#endif
#include <Alpha/Engine/detail/ModuleEntry.hpp>
#include <Alpha/Engine/RuntimeResources.hpp>
#if ALPHA_MEGADRIVE
#include <Alpha/Engine/detail/CartridgeHost.hpp>
#elif ALPHA_PACKED_GAME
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
#if !ALPHA_MEGADRIVE && __has_include(<string>)
using RuntimeName = std::string;
#else
using RuntimeName = const char*;
#endif

template<class T>
concept SceneTransactions = requires(T& host, void* context, Status (*run)(void*)) {
    { host.scene().withObjectRollback(context, run,
        typename std::remove_cvref_t<decltype(host.scene())>::CreationScope{}) } -> std::same_as<Status>;
};

template<class T>
struct RuntimeTransaction {
    using Scope = std::nullptr_t;
};

template<SceneTransactions T>
struct RuntimeTransaction<T> {
    using Scope = typename std::remove_cvref_t<decltype(std::declval<T&>().scene())>::CreationScope;
};

template<class T>
concept ModuleCatalog = requires(const T& host, SharedKey name) {
    { host.device().modules().hasModule(name) } -> std::same_as<Result<bool>>;
};

template<class T>
concept LoadsModules = requires(T& host, const RuntimePath& path) {
    { host.device().modules().loadModule(path) } -> std::same_as<Status>;
};

template<class T>
concept LoadsBuiltins = requires(T& host, ModuleEntry entry, ModuleApiEntry api) {
    { host.device().modules().loadBuiltin(entry, api) } -> std::same_as<Status>;
};

template<class T>
concept UnloadsModules = requires(T& host, SharedKey name) {
    { host.device().modules().unloadModule(name) } -> std::same_as<Status>;
};
}
}
