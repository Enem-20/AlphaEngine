#pragma once

#include <Alpha/Engine/GameFrame.hpp>
#include <Alpha/Engine/GameInput.hpp>
#include <Alpha/Engine/GameMesh.hpp>
#include <Alpha/Engine/GameResources.hpp>
#include <Alpha/Engine/GameUI.hpp>
#include <new>

namespace Alpha::Engine::detail {

template<class T> struct SessionStorage {
#if ALPHA_PS1
    T* value{};
    T& get() noexcept {
        alignas(T) static unsigned char storage[sizeof(T)];
        if (!value) value = ::new (storage) T;
        return *value;
    }
    ~SessionStorage() { if (value) value->~T(); }
#else
    T instance;
    T* const value = &instance;
    T& get() noexcept { return instance; }
#endif
};

template<class Resources>
class FrameLayers {
    SessionStorage<GameFrame> overlay_;
    SessionStorage<GameMeshRenderer> geometry_;
    SessionStorage<UI::GameCanvas> canvas_;
    bool (*atlas_)(FrameLayers&, Resources&){};
    unsigned char handle_[sizeof(GameHandle<Sprite>)]{};

public:
    GameFrame frame;

    UI::GameCanvas& ui() noexcept { return canvas_.get(); }
    GameMeshRenderer& meshes() noexcept { return geometry_.get(); }
    GameFrame& overlay() noexcept {
        auto& buffer = overlay_.get();
        if (!buffer.frame().atlas.valid()) buffer.setAtlas(frame.frame().atlas);
        return buffer;
    }

    template<class T> [[nodiscard]] Result<const T*> useAtlas(const char* path, Resources resources) {
        auto material = resources.template load<T>(path);
        if (!material) return fail(material.error());
        auto tag = resources.template handle<T>(path);
        if (!tag) return fail(tag.error());
        using Handle = GameHandle<T>;
        static_assert(sizeof(Handle) == sizeof(handle_) && std::is_trivially_copyable_v<Handle>);
        std::memcpy(handle_, &*tag, sizeof(Handle));
        atlas_ = [](FrameLayers& layers, Resources& storage) {
            Handle handle;
            std::memcpy(&handle, layers.handle_, sizeof(handle));
            auto* asset = storage.get(handle);
            if (!asset) return false;
            layers.frame.setAtlas(asset->texture());
            return true;
        };
        frame.setAtlas((*material)->texture());
        return *material;
    }

    [[nodiscard]] Status refresh(Resources resources) {
        if (!atlas_ || atlas_(*this, resources)) return {};
        atlas_ = nullptr;
        return fail("Active texture atlas was unloaded");
    }

    [[nodiscard]] Status appendOverlay() {
        if (!overlay_.value) return {};
        return frame.append(overlay_.value->frame());
    }

    [[nodiscard]] Status paint(unsigned width, unsigned height, GameInput keys) {
        if (!canvas_.value || !canvas_.value->size()) return {};
        UI::Navigation nav{keys.down(GameButton::Up), keys.down(GameButton::Down),
            keys.down(GameButton::Left), keys.down(GameButton::Right),
            keys.down(GameButton::Cross), keys.held(GameButton::Cross)};
        return canvas_.value->frame(width, height, nav, frame);
    }

    void reset() noexcept {
        frame.begin(atlas_ ? frame.frame().atlas : TexturePage{});
        if (overlay_.value) overlay_.value->begin();
    }
};
}
