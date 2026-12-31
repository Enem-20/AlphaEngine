#pragma once
#include <Alpha/Engine/detail/CartridgeScene.hpp>

namespace Alpha::Engine::detail {
template<class Objects>
class CartridgeArchive {
    using Scene = typename Objects::Scene;
    using P = FixedPersistence;
    RuntimeAccess& access_;
    Objects& objects_;
    SaveConnection extension_;

    static Scene& pending() {
        static Scene scene;
        return scene;
    }
    template<class T> static bool previewField(FixedReader& in) {
        T temporary{};
        return bool(in.read(temporary));
    }
    template<class... Extra> unsigned schema() const {
        constexpr auto base = P::schema(static_cast<Scene*>(nullptr), fixed_detail::Members<Extra...>{});
        return extension_ ? fixed_detail::mix(base, SaveConnection::schema) : base;
    }
    // Keep the serializer out of the frame loop and share it between save paths.
    template<class... Extra>
    [[gnu::noinline]] Result<unsigned> encode(void* buffer, unsigned size, const Extra&... progress) const {
        if (auto status = access_.requireIdle(); !status) return fail(status.error());
        RuntimeAccess::Exclusive guard(access_, "Save in progress");
        FixedWriter out(buffer, size, schema<Extra...>());
        if (!P::write(out, objects_.world.scene()) || !out.write(progress...)) return fail("Cannot encode scene");
        if (extension_) {
            if (auto s = extension_.write(out); !s) return fail(s.error());
        }
        return out.finish();
    }
    template<class... Extra>
    Status decode(const void* buffer, unsigned size, Extra&... progress) {
        if (auto s = access_.requireIdle(); !s) return s;
        RuntimeAccess::Exclusive guard(access_, "Load in progress");
        FixedReader in(buffer, size, schema<Extra...>());
        // Malformed fields, stale IDs and failed extension callbacks must leave
        // the running scene untouched. Allocate staging only in games that load.
        if (P::overlaps(buffer, size, objects_.world.scene()) ||
            (P::intersects(buffer, size, progress) || ...) ||
            (P::overlaps(&progress, sizeof(progress), objects_.world.scene()) || ...))
            return fail("Overlapping save storage");
        auto& staging = pending();
        auto check = in;
        if (!P::read<false>(check, staging, Scene::capacity) || !check.verify(progress...))
            return fail("Invalid scene archive");
        auto preview = in;
        if (!P::read<true>(preview, staging, Scene::capacity) || !(previewField<Extra>(preview) && ...))
            return fail("Invalid scene data");
        bool valid = true;
        staging.eachObject([&](auto& object) {
            const auto* tag = object.template getComponent<CartridgeTag>();
            if (!tag || tag->text[sizeof(tag->text) - 1]) valid = false;
        });
        if (!valid) return fail("Invalid object metadata");
        SaveConnection::Restore restore(extension_);
        if (extension_) {
            auto status = restore.stage(check, [&](unsigned long long id) {
                return id <= ~0u && staging.findObject(unsigned(id));
            });
            if (!status) return status;
        } else if (!check.finish()) return fail("Trailing archive data");
        if (auto s = objects_.world.shutdown(); !s) return s;
        if (!P::read<true>(in, objects_.world.scene(), Scene::capacity) || !in.read(progress...))
            return fail("Cannot restore scene");
        objects_.changed();
        restore.commit();
        return {};
    }
public:
    CartridgeArchive(RuntimeAccess& access, Objects& objects) : access_(access), objects_(objects) {}
    void relocate(void* runtime) { extension_.relocate(runtime); }
    Status attachSaveExtension(SaveExtension& extension) {
        if (auto s = access_.requireIdle(); !s) return s;
        return extension_.attach(extension);
    }
    // A borrowed view. Copy before the next archive or slot operation.
    Result<SharedKey> serializeGame(SharedKey format) const {
        if (!format.empty() && !(format == "AFS1")) return fail("Unsupported save format");
        if (GameSlot::busy_) return fail("Save storage busy");
        GameSlot::Lock lock;
        auto* scratch = GameSlot::scratch();
        auto size = encode(scratch, GameSlot::capacity);
        if (!size) return fail(size.error());
        return SharedKey(reinterpret_cast<const char*>(scratch), *size);
    }
    Status deserializeGame(SharedKey bytes, SharedKey format) {
        if (!format.empty() && !(format == "AFS1")) return fail("Unsupported save format");
        if (GameSlot::busy_) return fail("Save storage busy");
        GameSlot::Lock lock;
        return decode(bytes.data(), bytes.size());
    }
    template<class... Extra> Status saveGame(const char* path, const Extra&... progress) const {
        if (auto s = access_.requireIdle(); !s) return s;
        if (!path || path[0] == ':') return fail("Invalid or reserved save name");
        return GameSlot::encode(path, [&](void* data, unsigned size) { return encode(data, size, progress...); });
    }
    template<class... Extra> Status loadGame(const char* path, Extra&... progress) {
        if (auto s = access_.requireIdle(); !s) return s;
        if (!path || path[0] == ':') return fail("Invalid or reserved save name");
        return GameSlot::decode(path, [&](const void* data, unsigned size) { return decode(data, size, progress...); });
    }
    struct Completed {
        Status status;
        bool ready() const { return true; }
        Status get() const { return status; }
    };
    template<class... Extra> Completed saveGameAsync(const char* path, const Extra&... progress) const {
        return {saveGame(path, progress...)};
    }
};
}
