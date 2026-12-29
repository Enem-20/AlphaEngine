#pragma once

#include <Alpha/Engine/detail/GameArenas.hpp>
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

    template<class... T> Result<unsigned> writeSnapshot(GameWriter out, bool extended, const T&... progress) const {
        if (auto status = session_->scene().write(out); !status) return fail(status.error());
        if (auto status = session_->active->behaviours.write(out); !status) return fail(status.error());
        if (auto status = out.write(progress...); !status) return fail(status.error());
#if !ALPHA_PS1 || ALPHA_SCENE_WORLD || ALPHA_GAME_WORLDS
        if (extended && session_->saveExtension) {
            RuntimeAccess::Activation guard(session_->access());
            if (auto status = out.write(SaveConnection::schema); !status) return fail(status.error());
            if (auto status = session_->saveExtension.write(out); !status) return fail(status.error());
        }
#else
        (void)extended;
#endif
        return out.finish();
    }

    template<class... T> Result<unsigned> snapshot(GameWriter out, const T&... progress) const {
        if (auto status = session_->access().requireIdle(); !status) return fail(status.error());
        return writeSnapshot(out, true, progress...);
    }

    struct RecoveryBuffer {
        void* data{};
        ~RecoveryBuffer() { sceneArena().release(data); }
        RecoveryBuffer() = default;
        RecoveryBuffer(const RecoveryBuffer&) = delete;
        RecoveryBuffer& operator=(const RecoveryBuffer&) = delete;

        void reset() {
            sceneArena().release(data);
            data = nullptr;
        }

        bool allocate(unsigned size) {
            reset();
            data = sceneArena().allocate(size);
            return data != nullptr;
        }
    };

    template<class... T> Result<unsigned> prepareRecovery(RecoveryBuffer& backup, unsigned incomingSize,
                                                          const T&... progress) const {
        constexpr auto format = schema<T...>();
        constexpr unsigned maxSpeculativeBytes = 16 * 1024;
        auto measureAndWrite = [&](Result<unsigned>* previous) -> Result<unsigned> {
            auto size = writeSnapshot(GameWriter::measure(format), false, progress...);
            if (!size) return fail(size.error());
            if (previous && *size <= incomingSize) return static_cast<Result<unsigned>&&>(*previous);
            if (!backup.allocate(*size)) return fail("Insufficient memory to protect the current scene");
            auto saved = writeSnapshot(GameWriter(backup.data, *size, format), false, progress...);
            if (!saved) return fail(saved.error());
            if (*saved != *size) return fail("Current scene changed during recovery snapshot");
            return saved;
        };
        if (incomingSize <= maxSpeculativeBytes && backup.allocate(incomingSize)) {
            auto result = writeSnapshot(GameWriter(backup.data, incomingSize, format), false, progress...);
            if (result) return result;
            backup.reset();
            return measureAndWrite(&result);
        }
        return measureAndWrite(nullptr);
    }

    static Status finishSnapshot(GameReader& reader, [[maybe_unused]] unsigned trailer) {
#if !ALPHA_PS1 || ALPHA_SCENE_WORLD || ALPHA_GAME_WORLDS
        if (trailer && !reader.readBytes(trailer)) return fail("Truncated save extension");
#endif
        return reader.finish();
    }

    template<class... T> Status restoreFixed(GameReader in, unsigned incomingSize, unsigned trailer,
                                            const SceneReservePlan& plan, T&... progress) {
        RecoveryBuffer backup;
        auto saved = prepareRecovery(backup, incomingSize, progress...);
        if (!saved) return fail(saved.error());

        auto& world = session_->scene();
        auto& behaviours = session_->active->behaviours;
        auto replace = [&](GameReader reader, bool& committed, const SceneReservePlan* reservation) -> Status {
            if (auto status = world.replace(reader, [&] {
                    committed = true;
                    ++session_->sceneRevision;
                    world.reportCleanup(behaviours.close());
                }, reservation); !status) return status;
            if (auto status = behaviours.read(reader, world); !status) return status;
            if (auto status = reader.read(progress...); !status) return status;
            return finishSnapshot(reader, reservation ? trailer : 0);
        };
        bool committed = false;
        auto result = replace(in, committed, &plan);
        if (result || !committed) return result;

        bool recovering = false;
        auto restored = replace(GameReader(backup.data, *saved, schema<T...>()), recovering, nullptr);
        if (restored) return result;

        world.reportCleanup(result);
        world.reportCleanup(restored);
        world.reportCleanup(behaviours.close());
        world.discard();
        ++session_->sceneRevision;
        return fail("Save restore and recovery failed. The scene was cleared");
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
        SceneReservePlan plan;
        if (auto status = world.verify(check, &owners, &plan); !status) return status;
        if (auto status = session_->active->behaviours.verify(check, &owners); !status) return status;
        if (auto status = check.verify(progress...); !status) return status;
        unsigned trailer{};
#if !ALPHA_PS1 || ALPHA_SCENE_WORLD || ALPHA_GAME_WORLDS
        SaveConnection::Restore transaction(session_->saveExtension);
        if (session_->saveExtension) {
            trailer = check.remaining();
            unsigned schemaId{};
            if (!check.read(schemaId) || schemaId != SaveConnection::schema)
                return fail("Missing or invalid save extension");
            RuntimeAccess::Activation guard(session_->access());
            auto contains = [&](unsigned long long id) {
                return id <= ~0u && owners.contains(unsigned(id));
            };
            if (auto status = transaction.stage(check, contains); !status) return status;
        }
#endif
        if (auto status = check.finish(); !status) return status;
        auto result = restoreVerified(in, size - trailer, trailer, plan, progress...);
#if !ALPHA_PS1 || ALPHA_SCENE_WORLD || ALPHA_GAME_WORLDS
        if (result) transaction.commit();
#endif
        return result;
    }

    template<class... T> Status restoreVerified(GameReader& in, unsigned incomingSize, unsigned trailer,
                                                const SceneReservePlan& plan, T&... progress) {
        RuntimeAccess::Exclusive operation(session_->access(), "Scene restore in progress");
#if !ALPHA_PS1
        if constexpr (GameLimits::dynamic) {
            auto& world = session_->scene();
            auto finish = [&](SessionScene& state) -> Status {
                if (auto status = state.behaviours.read(in, *state.objects.value); !status) return status;
                if (auto status = in.read(progress...); !status) return status;
                return finishSnapshot(in, trailer);
            };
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
        return restoreFixed(in, incomingSize, trailer, plan, progress...);
    }

public:
    explicit PackedArchive(GameSession& session) noexcept : session_(&session) {}

    [[nodiscard]] Status attachSaveExtension(SaveExtension& extension) {
#if !ALPHA_PS1 || ALPHA_SCENE_WORLD || ALPHA_GAME_WORLDS
        if (auto status = session_->access().requireOwner(); !status) return status;
        return session_->saveExtension.attach(extension);
#else
        (void)extension;
        return fail("Save extensions are disabled for this PS1 build");
#endif
    }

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
