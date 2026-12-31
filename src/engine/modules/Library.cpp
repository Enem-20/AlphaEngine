#include "Library.hpp"

#include <atomic>
#include <bit>
#include <system_error>
#ifdef _WIN32
#  define WIN32_LEAN_AND_MEAN
#  include <windows.h>
#elif ALPHA_DYNAMIC_MODULES
#  include <dlfcn.h>
#  include <unistd.h>
#endif

namespace Alpha::Engine::detail {

ALPHA_API Result<fs::path> executableDirectory(const char* argv0) {
    std::error_code error;
#ifdef _WIN32
    std::wstring path(512, L'\0');
    for (;;) {
        const auto count = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
        if (!count) break;
        if (count < path.size()) {
            path.resize(count);
            return fs::path(std::move(path)).parent_path();
        }

        path.resize(path.size() * 2);
    }

#elif defined(__linux__)
    auto path = fs::read_symlink("/proc/self/exe", error);
    if (!error) return path.parent_path();
#endif
    if (!argv0 || !*argv0) return fail("Missing executable path");
    auto resolved = fs::canonical(argv0, error);
    if (error) return fail("Cannot locate executable: " + error.message());
    return resolved.parent_path();
}

Result<Stamp> stamp(const fs::path& path) {
    std::error_code ec;
    const auto modified = fs::last_write_time(path, ec);
    if (ec) return fail("Cannot stat module: " + ec.message());
    const auto size = fs::file_size(path, ec);
    if (ec) return fail("Cannot measure module: " + ec.message());
    return Stamp{modified, size};
}

#if ALPHA_DYNAMIC_MODULES
bool isPluginFile(const fs::path& path) {
#ifdef _WIN32
    constexpr auto suffix = ".dll";
#elif defined(__APPLE__)
    constexpr auto suffix = ".dylib";
#else
    constexpr auto suffix = ".so";
#endif
    return path.extension() == suffix && path.filename().native().front() != '.';
}

Status Library::open(const fs::path& source, Stamp expected) {
#ifdef _WIN32
    const auto pid = GetCurrentProcessId();
#else
    const auto pid = getpid();
#endif
    static std::atomic_uint64_t serial{};
    std::error_code ec;
    for (;;) {
        auto copy = source.parent_path() / (".alpha-" + std::to_string(pid) + "-" +
                                             std::to_string(++serial));
        copy += source.extension();
        if (fs::copy_file(source, copy, fs::copy_options::skip_existing, ec)) {
            shadow_ = std::move(copy);
            break;
        }
        if (ec) return fail("Cannot stage module: " + ec.message());
    }
    auto current = stamp(source);
    if (!current) return std::unexpected(std::move(current).error());
    if (*current != expected || fs::file_size(shadow_, ec) != expected.size || ec)
        return fail("Module changed during copy");
#ifdef _WIN32
    handle_ = LoadLibraryExW(shadow_.c_str(), nullptr,
                             LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    if (!handle_)
        return fail("LoadLibraryExW: " + std::system_category().message(GetLastError()));
#else
    handle_ = dlopen(shadow_.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!handle_) return fail(dlerror());
#endif
    return {};
}

Library::~Library() {
#ifdef _WIN32
    if (handle_) FreeLibrary(static_cast<HMODULE>(handle_));
#else
    if (handle_) dlclose(handle_);
#endif
    std::error_code ignored;
    if (!shadow_.empty()) fs::remove(shadow_, ignored);
}

Result<const Module*> Library::descriptor() {
#ifdef _WIN32
    auto entry = std::bit_cast<ModuleEntry>(
        GetProcAddress(static_cast<HMODULE>(handle_), "alphaModule"));
#else
    auto entry = std::bit_cast<ModuleEntry>(dlsym(handle_, "alphaModule"));
#endif
#ifdef _WIN32
    auto discover = std::bit_cast<ModuleApiEntry>(GetProcAddress(static_cast<HMODULE>(handle_), "alphaEngineApi"));
#else
    auto discover = std::bit_cast<ModuleApiEntry>(dlsym(handle_, "alphaEngineApi"));
#endif
    return validate(entry, discover);
}
#endif

Result<const Module*> Library::validate(ModuleEntry entry, ModuleApiEntry discover) {
    if (!entry) return fail("Missing alphaModule entry point");
    const Module* api = entry();
    if (!api) return fail("alphaModule returned an empty descriptor");
    // Only the first field is safe to read before the descriptor layout matches.
    if (api->abi != ModuleABI)
        return fail("Incompatible module ABI (engine " + std::to_string(ModuleABI) +
                    ", module " + std::to_string(api->abi) +
                    "). Rebuild the module with this SDK (Build Module in AlphaEditor) or restore the matching engine.");
    if (!api->name || !*api->name || bool(api->create) != bool(api->destroy) ||
        (api->behaviourCount && !api->behaviours) || api->phase > Phase::Layout ||
        (api->resources && (!api->resources->read || !api->resources->invalidate)))
        return fail("Invalid module descriptor");
    if (api->engineConcurrency > NativeConcurrency::Concurrent) return fail("Invalid concurrency policy");
    if (api->scheduling > ObjectScheduling::Grouped) return fail("Invalid object scheduling policy");
    for (std::size_t i = 0; i < api->services.size(); ++i) {
        const auto& entry = api->services[i];
        if (entry.key.type.empty() || entry.key.id != serviceHash(entry.key.type) || !entry.table || !entry.key.size || !std::has_single_bit(entry.key.alignment) ||
            reinterpret_cast<std::uintptr_t>(entry.table) % entry.key.alignment)
            return fail("Invalid service descriptor");
        for (const auto& previous : api->services.first(i))
            if (previous.key.type == entry.key.type) return fail("Duplicate module service");
        if (!entry.valid || !entry.valid(entry.table, api->create != nullptr))
            return fail("Invalid service: " + std::string(entry.key.type));
    }
    if (!api->engine && discover) {
        resolvedModule_ = *api;
        resolvedModule_.engine = discover();
        api = &resolvedModule_;
    }
    if (api->loaderCount && !api->loaders) return fail("Missing asset loaders");
    if (api->engine && api->engine->settingsCount) {
        if (api->settings) return fail("Use either automatic or explicit module settings");
        resolvedModule_ = *api;
        resolvedModule_.settings = api->engine->settings;
        resolvedModule_.settingsCount = api->engine->settingsCount;
        api = &resolvedModule_;
    }
    if (api->settingsCount && !api->settings) return fail("Missing settings descriptors");
    for (const auto& section : api->sections()) {
        if (!section.name || !*section.name || !section.prepare || !section.release)
            return fail("Invalid settings descriptor");
#if !ALPHA_DOCUMENT_FORMATS
        return fail("Module settings require document support");
#endif
    }
    for (std::size_t i = 0; i < api->behaviourCount; ++i) {
        const auto& b = api->behaviours[i];
        if (!b.type || !*b.type || !b.create || !b.destroy || !b.onEvent || bool(b.save) != bool(b.load)
            || bool(b.saveDocument) != bool(b.loadDocument) || (b.saveDocument && !b.save))
            return fail("Invalid behaviour descriptor");
        for (std::size_t j = 0; j < i; ++j)
            if (std::string_view(b.type) == api->behaviours[j].type)
                return fail(std::string("Duplicate behaviour type: ") + b.type + " in " + api->name);
    }
    return api;
}

}
