#pragma once

#include "PlayApi.hpp"
#include <Alpha/Json/Json.hpp>
#include <Alpha/Engine/System.hpp>
#include <filesystem>
#include <atomic>
#include <memory>
#include <chrono>

namespace Editor {

class PlayModules {
    using Path = std::filesystem::path;
    struct Build {
        Path copy;
        std::filesystem::file_time_type stamp{};
        Alpha::Engine::DynamicLibrary library;
        const PlayApi* api{};
        ~Build() {
            library = {};
            std::error_code ec;
            if (!copy.empty())
                std::filesystem::remove(copy, ec);
        }
    };

    Path source_;
    std::shared_ptr<Build> current_;

  public:
    PlayModules(Path directory, Path library) : source_(std::move(directory) / library) {}
#ifdef ALPHA_PLAY_LIBRARY
    explicit PlayModules(Path directory) : PlayModules(std::move(directory),ALPHA_PLAY_LIBRARY) {}
#endif

    using Lease = std::shared_ptr<const PlayApi>;

    Alpha::Engine::Result<Alpha::Json::Value> editorLayout() const {
        auto symbol = current_->library.symbol("alphaEditorLayout");
        if (!symbol) return Alpha::Engine::fail("Build Module to load editor/ui.hpp");
        Alpha::Json::Value document;
        reinterpret_cast<void (*)(Alpha::Json::Value&)>(*symbol)(document);
        return document;
    }

    Alpha::Engine::Result<Lease> acquire() {
        using Alpha::Engine::fail;
        namespace fs = std::filesystem;
        std::error_code ec;
        auto stamp = fs::last_write_time(source_, ec);
        if (ec)
            return fail(source_.string() + " - " + ec.message());
        if (current_ && current_->stamp == stamp)
            return Lease(current_, current_->api);
        auto build = std::make_shared<Build>();
        static std::atomic_uint64_t sequence{};
        const auto token = std::chrono::steady_clock::now().time_since_epoch().count();
        auto copy = source_.parent_path() / ("play-" + std::to_string(token) + "-" + std::to_string(sequence++) + source_.extension().string());
        if (!fs::copy_file(source_, copy, ec))
            return fail("Cannot stage game module - " + ec.message());
        build->copy = copy;
        build->stamp = stamp;
        if (fs::last_write_time(source_, ec) != stamp || ec)
            return fail("Game build still in progress");
        auto library = Alpha::Engine::DynamicLibrary::open(copy);
        if (!library) return fail(library.error());
        build->library = std::move(*library);
        auto symbol = build->library.symbol("alphaPlay");
        if (!symbol) return fail(symbol.error());
        auto entry = reinterpret_cast<Entry>(*symbol);
        auto* api = entry();
        if (!api || !api->compatible()) return fail("Incompatible game module");
        build->api = api;
        current_ = std::move(build);
        return Lease(current_, api);
    }

    struct Loaded {
        Lease lease;
        operator const PlayApi*() const & { return lease.get(); }
        operator const PlayApi*() const && = delete;
        const PlayApi* operator->() const { return lease.get(); }
    };
    Alpha::Engine::Result<Loaded> load() {
        auto lease = acquire();
        if (!lease) return Alpha::Engine::fail(lease.error());
        return Loaded{std::move(*lease)};
    }
};

}
