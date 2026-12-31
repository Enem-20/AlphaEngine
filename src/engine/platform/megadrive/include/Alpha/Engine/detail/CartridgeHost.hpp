#pragma once
#include <Alpha/Engine/detail/CartridgeArchive.hpp>

#include <Alpha/Engine/MeshLayer.hpp>

namespace Alpha::Engine::detail {
class CartridgeLayers {
    RenderFrame hud_;
public:
    RenderFrame frame;
    RenderFrame& ui() { return hud_; }
    RenderFrame& overlay() { return hud_; }
    MegaDrive::MeshLayer geometry{frame};
    MegaDrive::MeshLayer& meshes() { return geometry; }
    void reset() { frame.reset(); hud_.reset(); }

    template<class T> Result<const T*> useAtlas(const char* name, RuntimeResources resources) {
        auto asset = resources.loadResource(name);
        if (!asset) return fail(asset.error());
        if (asset->size() != sizeof(T) || reinterpret_cast<__UINTPTR_TYPE__>(asset->data()) % alignof(T))
            return fail("Atlas layout mismatch");
        return reinterpret_cast<const T*>(asset->data());
    }
};

template<unsigned N, class... Components>
class CartridgeHost {
    using Objects = CartridgeScene<N, Components...>;
    struct Session {
        GameDevice device;
        Objects objects{device};
        CartridgeArchive<Objects> archive{device.access, objects};
        CartridgeLayers layers;
    };
    Session* session_;
    static inline bool inUse_{};
    explicit CartridgeHost(Session* s) : session_(s) {}
    Status step(float dt, bool simulate, auto&& afterUpdate, const RenderFrame* extra) {
        return device().access.frame([&]() -> Status {
            struct Reset {
                CartridgeLayers& layers;
                ~Reset() { layers.reset(); }
            } guard{presentation()};
            // A positive IEEE-754 float up to one, without a soft-float comparison.
            const auto bits = __builtin_bit_cast(unsigned, dt);
            if (!bits || bits > 0x3f800000u) return fail("Invalid simulation step");
            device().audio().update();
            if (simulate)
                if (auto s = scene().advance(dt, device().input(), device().jobs()); !s) return s;
            if (auto s = invokeChecked(afterUpdate); !s) return s;
            auto& layers = presentation();
            scene().draw(layers.frame);
            return device().present(layers.frame, layers.overlay(), extra);
        });
    }
public:
    using Configuration = GameConfig;
    using SettingsData = GamePreferences;
    using ObjectId = unsigned;
    CartridgeHost(const CartridgeHost&) = delete;
    CartridgeHost(CartridgeHost&& other) noexcept : session_(other.session_) { other.session_ = nullptr; }
    ~CartridgeHost() {
        if (!session_) return;
        (void)shutdown();
        session_->~Session();
        inUse_ = false;
    }
    static Result<CartridgeHost> create(GameConfig config, const char*) {
        if (inUse_) return fail("Cartridge already active");
        alignas(Session) static unsigned char bytes[sizeof(Session)];
        auto* s = ::new (bytes) Session;
        if (auto status = s->device.open(config); !status) {
            s->~Session();
            return fail(status.error());
        }
        inUse_ = true;
        return CartridgeHost(s);
    }
    GameDevice& device() const { return session_->device; }
    Objects& scene() const { return session_->objects; }
    auto& presentation() { return session_->layers; }
    auto& archive() const { return session_->archive; }
    void relocateRuntime(void* runtime) { if (session_) archive().relocate(runtime); }
    RuntimeResources resources() const { return {device().catalog, device().jobs()}; }
    unsigned assetRevision() const { return resources().revision(); }
    Status advanceScripts(float dt, GameInput input) {
        return device().access.frame([&] { return scene().advance(dt, input, device().jobs()); });
    }
    Status tick(float dt) { return step(dt, true, [] {}, nullptr); }
    Status tick(float dt, const RenderFrame& extra) { return step(dt, true, [] {}, &extra); }
    template<class F> Status tick(float dt, bool simulate, F&& afterUpdate) {
        return step(dt, simulate, afterUpdate, nullptr);
    }
    bool shouldQuit() const { return device().shouldQuit(); }
    Status shutdown() {
        return device().access.shutdown([&] {
            auto s = scene().world.shutdown();
            device().close();
            return s;
        });
    }
};
using PackedHost = CartridgeHost<32, Sprite, MegaDrive::Body2D, MegaDrive::Body3D>;
}
