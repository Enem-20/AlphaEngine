#pragma once

#include <Alpha/Engine/SaveFile.hpp>
#include <functional>
#include <future>
#include <optional>

namespace Alpha::Json { struct Value; }
namespace Alpha::Engine { class SaveExtension; }

namespace Alpha::Engine::detail {

struct World;

class ALPHA_API SceneArchive final {
public:
    explicit SceneArchive(World& world) noexcept : world_(&world) {}

    [[nodiscard]] Status attachSaveExtension(SaveExtension& extension);
    [[nodiscard]] Result<std::string> serializeGame(std::string_view format = {}) const;
    [[nodiscard]] Status deserializeGame(std::string_view bytes, std::string_view format = {});
    [[nodiscard]] Status saveGame(const std::filesystem::path& path) const;
    [[nodiscard]] std::future<Status> saveGameAsync(std::filesystem::path path);
    [[nodiscard]] Status loadGame(const std::filesystem::path& path);

    template<class T> [[nodiscard]] Status saveGame(const std::filesystem::path& path, const T& progress) const {
        auto format = detail::slotFormat(path);
        if (!format) return std::unexpected(std::move(format).error());
        auto bytes = packProgress(*format, progress);
        if (!bytes) return std::unexpected(std::move(bytes).error());
        return writeSlot(path, *bytes, !format->empty());
    }
    template<class T>
    [[nodiscard]] std::future<Status> saveGameAsync(std::filesystem::path path, const T& progress) {
        const auto format = detail::slotFormat(path);
        if (!format) return failedSave(format.error());
        return queueSave(std::move(path), packProgress(*format, progress), !format->empty());
    }
    template<class T> [[nodiscard]] Status loadGame(const std::filesystem::path& path, T& progress) {
        static_assert(std::is_nothrow_swappable_v<T>, "Loading requires a nonthrowing swap");
        std::optional<T> pending;
        auto read = [&](std::string_view bytes, const Json::Value* document) -> Status {
#if ALPHA_DOCUMENT_FORMATS
            auto value = document ? fromValue<T>(*document) : deserialize<T>(bytes);
#else
            (void)document;
            auto value = deserialize<T>(bytes);
#endif
            if (!value) return std::unexpected(std::move(value).error());
            pending.emplace(std::move(*value));
            return {};
        };
        if (auto status = loadSlot(path, read); !status) return status;
        using std::swap;
        swap(progress, *pending);
        return {};
    }

private:
    friend class DesktopHost;
    [[nodiscard]] Status loadResource(const std::string& path);
    World* world_;
    using ProgressReader = std::function<Status(std::string_view, const Json::Value*)>;
    template<class T> Result<std::string> packProgress(std::string_view format, const T& progress) const {
#if ALPHA_DOCUMENT_FORMATS
        if (!format.empty()) {
            auto value = toValue(progress);
            if (!value) return std::unexpected(std::move(value).error());
            return snapshot(format, {}, &*value);
        }
#endif
        auto bytes = serialize(progress);
        if (!bytes) return bytes;
        return snapshot(format, std::move(*bytes), nullptr);
    }
    static Status writeSlot(const std::filesystem::path&, std::string_view, bool document);
    static std::future<Status> failedSave(std::string message);
    std::future<Status> queueSave(std::filesystem::path path, Result<std::string> bytes, bool document);
    Status loadSlot(const std::filesystem::path&, const ProgressReader&);
    Result<std::string> snapshot(std::string_view, std::string, const Json::Value*) const;
    Status restore(std::string_view, std::string_view, const ProgressReader&);
    Status applySnapshot(std::string_view, std::string_view, const ProgressReader&);
};

}
