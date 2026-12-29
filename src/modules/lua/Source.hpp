#pragma once

#include <Alpha/Engine/Module.hpp>

#include <atomic>
#include <expected>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>

namespace Alpha::Engine::LuaBindings {

class Source {
    using Text = std::shared_ptr<const std::string>;
    struct File {
        ResourceAccess source;
        explicit File(ResourceAccess services) : source(services) {}
        std::size_t users{};
        std::mutex refresh;
        std::atomic_uint64_t checked{}, version{};
        Text text;
        Text preview;
        std::uint64_t generation{};
        std::atomic_bool published{};

        static void receive(void* data, const char* bytes, std::size_t size, std::uint64_t id) noexcept {
            auto& file = *static_cast<File*>(data);
            if ((!bytes && size) || size > std::string{}.max_size()) {
                file.text.reset();
                return;
            }
            if (!file.text || file.version.load(std::memory_order_relaxed) != id) {
                file.text = std::make_shared<const std::string>(bytes ? bytes : "", size);
                file.version.store(id, std::memory_order_relaxed);
            }
        }
    };

    using Registry = std::map<std::pair<void*, std::string>, File>;
    static inline Registry files;
    static inline std::mutex registry;
    Registry::iterator entry;
    std::optional<std::uint64_t> seen;
    bool fromPreview{};

public:
    Source(const ResourceAccess& host, const char* path) {
        std::lock_guard lock(registry);
        entry = files.try_emplace(std::make_pair(host.context, std::string(path)), host).first;
        ++entry->second.users;
    }
    ~Source() {
        std::lock_guard lock(registry);
        if (!--entry->second.users) files.erase(entry);
    }
    Source(const Source&) = delete;
    Source& operator=(const Source&) = delete;

    const char* path() const noexcept { return entry->first.second.c_str(); }

    // A worker may publish the first successful load. Once published, only
    // the owner may change or clear the preview, in a gap between ticks.
    bool published() const noexcept { return entry->second.published.load(std::memory_order_acquire); }
    void publish(Text source) noexcept {
        auto& file = entry->second;
        file.preview = std::move(source);
        ++file.generation;
        if (!file.preview) file.checked.store(0, std::memory_order_release);
        file.published.store(bool(file.preview), std::memory_order_release);
    }
    void acceptPreview() noexcept {
        seen = entry->second.generation;
        fromPreview = true;
    }

    std::expected<Text, const char*> read(bool restore = false) noexcept {
        auto& file = entry->second;
        if (published()) {
            if (!restore && fromPreview && seen == file.generation) return Text{};
            acceptPreview();
            return file.preview;
        }
        if (fromPreview) {
            fromPreview = false;
            seen.reset();
        }
        const auto& host = file.source;
        auto epoch = host.revision();
        if (!restore && epoch && seen && *seen && file.checked.load(std::memory_order_acquire) == epoch &&
            file.version.load(std::memory_order_relaxed) == *seen) return Text{};

        std::lock_guard lock(file.refresh);
        epoch = host.revision();
        if (restore || !epoch || file.checked.load(std::memory_order_relaxed) != epoch) {
            if (!host.readResource(host.context, path(), File::receive, &file)) file.text.reset();
            if (!file.text) file.version.store(0, std::memory_order_relaxed);
            file.checked.store(epoch, std::memory_order_release);
        }
        if (!file.text) return std::unexpected("asset unavailable");
        const auto version = file.version.load(std::memory_order_relaxed);
        if (seen == version) return Text{};
        seen = version;
        return file.text;
    }
};

}
