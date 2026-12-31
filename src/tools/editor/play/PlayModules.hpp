#pragma once

#include "PlayApi.hpp"
#include <Alpha/Json/Json.hpp>
#include <Alpha/Engine/System.hpp>
#include <filesystem>
#include <atomic>
#include <memory>
#include <chrono>
#include <optional>
#include <utility>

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
    using Stamp = std::filesystem::file_time_type;
    std::optional<Stamp> observed_, attempted_;
    unsigned retries_{};
    std::chrono::steady_clock::time_point pollAt_{};

  public:
    PlayModules(Path directory, Path library) : source_(std::move(directory) / library) {}
#ifdef ALPHA_PLAY_LIBRARY
    explicit PlayModules(Path directory) : PlayModules(std::move(directory),ALPHA_PLAY_LIBRARY) {}
#endif

    using Lease = std::shared_ptr<const PlayApi>;

    bool replacementReady() {
        auto now = std::chrono::steady_clock::now();
        if (!current_ || current_->api->reloadKey.empty() || now < pollAt_) return false;
        pollAt_ = now + std::chrono::milliseconds(300);
        std::error_code ec;
        auto stamp = std::filesystem::last_write_time(source_, ec);
        if (ec || current_->stamp == stamp || attempted_ == stamp) {
            observed_.reset();
            retries_ = 0;
            return false;
        }
        if (observed_ != stamp) retries_ = 0;
        return std::exchange(observed_, stamp) == stamp;
    }

    Alpha::Engine::Result<Alpha::Json::Value> editorLayout() const {
        if (!current_) return Alpha::Engine::fail("No game module loaded");
        auto symbol = current_->library.symbol("alphaEditorLayout");
        if (!symbol) return Alpha::Engine::fail("Build Module to load editor/ui.hpp");
        Alpha::Json::Value document;
        reinterpret_cast<void (*)(Alpha::Json::Value&)>(*symbol)(document);
        return document;
    }

    Alpha::Engine::Result<Lease> acquire() {
        return acquire([](const Lease&) -> Alpha::Engine::Status { return {}; });
    }
    Alpha::Engine::Result<Lease> acquire(auto&& beforePublish) {
        using Alpha::Engine::fail;
        namespace fs = std::filesystem;
        std::error_code ec;
        auto stamp = fs::last_write_time(source_, ec);
        if (ec)
            return fail(source_.string() + " - " + ec.message());
        if (current_ && current_->stamp == stamp)
            return Lease(current_, current_->api);
        if (++retries_ >= 3) attempted_ = stamp;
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
        attempted_ = stamp;
        if (api && api->version != PlayApi::revision)
            return fail("Game module Play API " + std::to_string(api->version) + ", editor requires " +
                        std::to_string(PlayApi::revision) + ". Rebuild the module with the current editor SDK.");
        if (!api || !api->compatible()) return fail("Incompatible game module");
        build->api = api;
        if (auto status = beforePublish(Lease(build, api)); !status) return fail(status.error());
        current_ = std::move(build);
        observed_.reset();
        attempted_.reset();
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
