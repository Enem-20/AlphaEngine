#pragma once

#include <Alpha/Engine/detail/GameSession.hpp>
#include <Alpha/Engine/detail/PackedSlots.hpp>
#include <Alpha/Engine/GameArchive.hpp>
#if !ALPHA_PS1
#include <Alpha/Engine/SaveFile.hpp>
#endif
#if __has_include(<string>) && __has_include(<string_view>)
#include <string>
#include <string_view>
#endif

namespace Alpha::Engine::detail {

class PackedArchive final {
    GameSession* session_;

    template<class... T> static consteval unsigned schema() {
        return fixed_detail::mix(fixed_detail::hash("Alpha.Scene.v1"), fixed_detail::Members<T...>::digest());
    }

    template<class... T> Result<unsigned> snapshot(GameWriter out, const T&... progress) const {
        if (auto status = session_->access().requireIdle(); !status) return fail(status.error());
        if (auto status = session_->scene().write(out); !status) return fail(status.error());
        if (auto status = session_->active->behaviours.write(out); !status) return fail(status.error());
        if (auto status = out.write(progress...); !status) return fail(status.error());
        return out.finish();
    }

#if __has_include(<string>) && __has_include(<string_view>)
    template<class... T> Result<std::string> serialize(const T&... progress) const {
        auto size = snapshot(GameWriter::measure(schema<T...>()), progress...);
        if (!size) return fail(size.error());
#if ALPHA_PS1
        if (*size > GameSlot::maxCapacity) return fail("Scene exceeds memory card capacity");
#endif
        std::string bytes(*size, '\0');
        auto written = snapshot(GameWriter(bytes.data(), *size, schema<T...>()), progress...);
        if (!written) return fail(written.error());
        if (*written != *size) return fail("Scene changed during serialization");
        return bytes;
    }
#endif

#if !ALPHA_PS1
    static Result<std::filesystem::path> destination(const auto& path) {
        if constexpr (std::is_pointer_v<std::decay_t<decltype(path)>>)
            if (!path) return fail("Missing save path");
        std::filesystem::path file(path);
        if (file.empty() || file.native().find(std::filesystem::path::value_type{}) != file.native().npos)
            return fail("Invalid save path");
        return file;
    }

    static bool fileSave(const std::filesystem::path& path) {
        return path.has_extension() || path.is_absolute();
    }

    static Status saveSnapshot(const std::filesystem::path& path, const Result<std::string>& bytes) {
        if (!bytes) return fail(bytes.error());
        if (fileSave(path)) {
            auto format = slotFormat(path);
            if (!format) return fail(format.error());
            return writeSaveFile(path, *bytes);
        }
        const auto size = static_cast<unsigned>(bytes->size());
        return PackedSlots::encode(path, size, [&](void* data, unsigned capacity) -> Result<unsigned> {
            if (size > capacity) return fail("Save exceeds slot capacity");
            std::memcpy(data, bytes->data(), size);
            return size;
        });
    }
#endif

    template<class... T> [[nodiscard]] Status restore(const void* buffer, unsigned size, T&... progress) {
        if (auto status = session_->access().requireIdle(); !status) return status;
        GameReader in(buffer, size, schema<T...>());
        auto check = in;
        if (!check.valid()) return fail("Invalid or incompatible save");
        auto& world = session_->scene();
        SceneOwners owners;
        if (auto status = world.verify(check, &owners); !status) return status;
        if (auto status = session_->active->behaviours.verify(check, &owners); !status) return status;
        if (auto status = check.verify(progress...); !status) return status;
        if (auto status = check.finish(); !status) return status;
        RuntimeAccess::Exclusive operation(session_->access(), "Scene restore in progress");
        auto finish = [&](SessionScene& state) -> Status {
            if (auto status = state.behaviours.read(in, *state.objects.value); !status) return status;
            if (auto status = in.read(progress...); !status) return status;
            return in.finish();
        };
#if !ALPHA_PS1
        if constexpr (GameLimits::dynamic) {
            std::unique_ptr<SessionScene> next{new (std::nothrow) SessionScene};
            if (!next) return fail("Scene allocation failed");
            if (auto status = SceneCodec::construct(session_->bind(*next), in); !status) return status;
            if (auto status = finish(*next); !status) return status;
            session_->active.swap(next);
            ++session_->sceneRevision;
            world.reportCleanup(next->behaviours.close());
            world.reportCleanup(world.shutdown());
            return {};
        }
#endif
        // Fixed pools cannot hold two scenes. Reserve and validate the new
        // columns before entering the irreversible teardown phase.
        if (auto status = world.replace(in, [&] {
                ++session_->sceneRevision;
                world.reportCleanup(session_->active->behaviours.close());
            }); !status) return status;
        return finish(*session_->active);
    }

public:
    explicit PackedArchive(GameSession& session) noexcept : session_(&session) {}

#if __has_include(<string>) && __has_include(<string_view>)
    [[nodiscard]] Result<std::string> serializeGame(std::string_view format = {}) const {
        if (!format.empty() && format != "asav") return fail("Document formats unavailable in this build");
        return serialize();
    }
    [[nodiscard]] Status deserializeGame(std::string_view bytes, std::string_view format = {}) {
        if (!format.empty() && format != "asav") return fail("Document formats unavailable in this build");
        if (bytes.size() > ~0u) return fail("Save exceeds archive size limit");
        return restore(bytes.data(), static_cast<unsigned>(bytes.size()));
    }
#endif

    template<class... T> [[nodiscard]] Status saveGame(const auto& path, const T&... progress) const {
#if ALPHA_PS1
        auto size = snapshot(GameWriter::measure(schema<T...>()), progress...);
        if (!size) return fail(size.error());
        return PackedSlots::encode(path, *size, [&](void* buffer, unsigned capacity) {
            return snapshot(GameWriter(buffer, capacity, schema<T...>()), progress...);
        });
#else
        auto file = destination(path);
        if (!file) return fail(file.error());
        return saveSnapshot(*file, serialize(progress...));
#endif
    }

    template<class... T> [[nodiscard]] GameTask<Status> saveGameAsync(const auto& path, const T&... progress) {
#if ALPHA_PS1
        return session_->device.jobs().submit([result = saveGame(path, progress...)]() mutable {
            return static_cast<Status&&>(result);
        });
#else
        return session_->device.jobs().submit([file = destination(path), bytes = serialize(progress...)]() -> Status {
            if (!file) return fail(file.error());
            return saveSnapshot(*file, bytes);
        });
#endif
    }

    template<class... T> [[nodiscard]] Status loadGame(const auto& slot, T&... progress) {
        if (auto status = session_->access().requireIdle(); !status) return status;
#if !ALPHA_PS1
        auto file = destination(slot);
        if (!file) return fail(file.error());
        if (fileSave(*file)) {
            std::error_code error;
            if (std::filesystem::exists(*file, error) || error || file->is_absolute()) {
                auto bytes = readSaveFile(*file);
                if (!bytes) return fail(bytes.error());
                return restore(bytes->data(), static_cast<unsigned>(bytes->size()), progress...);
            }
        }
#endif
        return PackedSlots::decode(slot, [&](const void* buffer, unsigned size) {
            return restore(buffer, size, progress...);
        });
    }
};

}
