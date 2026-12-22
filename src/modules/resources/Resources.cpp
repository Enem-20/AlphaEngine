#include <Alpha/Engine/Module.hpp>
#include <Alpha/Contracts/Result.hpp>
#include <ResourceManager.hpp>
#include "ResourceUpdates.hpp"
#if ALPHA_NATIVE_WATCH
#  include "Watch.hpp"
#endif
#if ALPHA_REMOTE_ASSETS
#  include "sync/RemoteAssets.hpp"
#endif

#include <algorithm>
#include <filesystem>
#include <new>
#include <string>
#include <string_view>

#ifdef _WIN32
#  define WIN32_LEAN_AND_MEAN
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <windows.h>
#endif

namespace {
using namespace Alpha::Engine;
namespace fs = std::filesystem;

Result<fs::path> utf8Path(const char* text) {
    if (!text || !*text) return fail("Empty resource path");
#ifdef _WIN32
    constexpr auto flags = MB_ERR_INVALID_CHARS;
    const int size = MultiByteToWideChar(CP_UTF8, flags, text, -1, nullptr, 0);
    if (!size) return fail("Invalid UTF-8 resource path");
    std::wstring path(static_cast<std::size_t>(size), L'\0');
    if (!MultiByteToWideChar(CP_UTF8, flags, text, -1, path.data(), size))
        return fail("Cannot convert resource path");
    path.pop_back();
    return fs::path(std::move(path));
#else
    return fs::path(text);
#endif
}

Result<fs::path> resolvedPath(const fs::path& path) {
    std::error_code error;
    auto file = fs::weakly_canonical(path, error);
    if (error) return fail("Cannot resolve resource path: " + error.message());
    return file;
}

Result<fs::path> relativePath(const char* name) {
    auto path = utf8Path(name);
    if (!path) return path;
    if (path->has_root_path() || std::find(path->begin(), path->end(), "..") != path->end())
        return fail("Expected a relative resource path");
    return path;
}

struct Provider {
    const detail::ResourceUpdates host;
    const fs::path root;
    ResourceManager manager;
#if ALPHA_NATIVE_WATCH
    detail::ResourceWatch watch{root};
#endif
#if ALPHA_REMOTE_ASSETS
    detail::RemoteAssets remote{host};
#endif

    Provider(detail::ResourceUpdates updates, fs::path directory, const ResourceMemory& memory)
        : host(updates), root(std::move(directory)), manager(memory) {}

    bool autoReload(const char* name, const fs::path& relative) const {
        if (!host.autoReloadResource) return true;
        const std::string_view path(name);
        if (!path.starts_with("./") && !path.contains("//") && !path.contains("/./")
#ifdef _WIN32
            && !path.contains('\\')
#endif
        ) return host.autoReloadResource(host.context, name);
        const auto normalized = relative.lexically_normal().generic_u8string();
        return host.autoReloadResource(host.context, reinterpret_cast<const char*>(normalized.c_str()));
    }

    Result<fs::path> resolve(const fs::path& relativePath) const {
        auto file = resolvedPath(root / relativePath);
        if (!file) return file;
        const auto relative = file->lexically_relative(root);
        if (relative.empty() || *relative.begin() == "..") return fail("Resource outside asset root");
        return file;
    }
};

void* create(const Host* host) noexcept {
    auto path = utf8Path(host->assetRoot);
    if (!path) {
        host->reportError(host->context, path.error().c_str());
        return nullptr;
    }
    auto root = resolvedPath(*path);
    if (!root) {
        host->reportError(host->context, root.error().c_str());
        return nullptr;
    }
    detail::ResourceUpdates updates{host->context, host->nextResourceVersion, host->autoReloadResource, host->log};
    return new (std::nothrow) Provider(updates, std::move(*root),
                                       host->resourceMemory ? *host->resourceMemory : ResourceMemory{});
}

void destroy(void* state) noexcept { delete static_cast<Provider*>(state); }

bool changed([[maybe_unused]] void* state) noexcept {
    bool dirty = false;
#if ALPHA_REMOTE_ASSETS
    dirty = static_cast<Provider*>(state)->remote.changed();
#endif
#if ALPHA_NATIVE_WATCH
    dirty = static_cast<Provider*>(state)->watch.changed() || dirty;
#elif ALPHA_POLL_RESOURCES
    dirty = true;
#endif
    return dirty;
}

bool readChecked(void* state, const char* name, Receive receive, void* context,
                 char* error, std::size_t capacity) noexcept {
    auto& provider = *static_cast<Provider*>(state);
    if (!receive) return false;
    const auto relative = relativePath(name);
    if (!relative) return detail::assetError(error, capacity, relative.error());
    const bool refresh = provider.autoReload(name, *relative);
    fs::path key;
    if (!refresh) {
#if ALPHA_REMOTE_ASSETS
        if (provider.remote.read(name, receive, context, true)) return true;
#endif
        key = provider.root / relative->lexically_normal();
        if (const auto cached = provider.manager.cachedFile(key)) {
            const auto& snapshot = **cached;
            receive(context, snapshot.bytes.data(), snapshot.bytes.size(), snapshot.version);
            return true;
        }
    }
    const auto file = provider.resolve(*relative);
    if (!file) return detail::assetError(error, capacity, file.error());
#if ALPHA_REMOTE_ASSETS
    if (provider.remote.read(name, receive, context)) return true;
#endif
    const auto& host = provider.host;
    const auto data = refresh ? provider.manager.readFile(*file, host.nextResourceVersion, host.context)
                              : provider.manager.readFileOnce(*file, host.nextResourceVersion, host.context, key);
    if (!data) return detail::assetError(error, capacity, data.error());
    const auto& snapshot = **data;
    receive(context, snapshot.bytes.data(), snapshot.bytes.size(), snapshot.version);
    return true;
}

bool read(void* state, const char* name, Receive receive, void* context) noexcept {
    return readChecked(state, name, receive, context, nullptr, 0);
}

bool invalidateChecked(void* state, const char* name) noexcept {
    auto& provider = *static_cast<Provider*>(state);
    const auto relative = relativePath(name);
    if (!relative) return false;
    const auto file = provider.resolve(*relative);
    if (!file) return false;
#if ALPHA_REMOTE_ASSETS
    provider.remote.invalidate(name);
#endif
    const auto key = provider.root / relative->lexically_normal();
    if (key != *file && !provider.manager.invalidateFile(key)) return false;
    return provider.manager.invalidateFile(*file).has_value();
}

void invalidate(void* state, const char* name) noexcept {
    (void)invalidateChecked(state, name);
}

bool writablePath(void* state, const char* name, Resources::Store store, void* context) noexcept {
    const auto& provider = *static_cast<Provider*>(state);
    const auto relative = relativePath(name);
    if (!relative) return false;
    auto file = provider.resolve(*relative);
    if (!file || *file == provider.root || !file->has_filename()) return false;
    return store(context, file->c_str());
}

}

ALPHA_MODULE const Alpha::Engine::Module* alphaModule() noexcept {
    static const Alpha::Engine::Resources resources{read, invalidate, invalidateChecked, writablePath, readChecked, changed};
    static const Alpha::Engine::Module api{
        .name = "AlphaResources",
        .create = create,
        .destroy = destroy,
        .resources = &resources,
    };
    return &api;
}
