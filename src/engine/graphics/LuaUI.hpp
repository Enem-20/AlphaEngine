#pragma once

#include <Alpha/Engine/GameLua.hpp>
#include <Alpha/Engine/GameUI.hpp>
#include <Alpha/Engine/detail/ScriptFields.hpp>

#if ALPHA_PORTABLE_LUA && ALPHA_HAS_STATIC_REFLECTION
namespace Alpha::Engine::UI {

class LuaScreen {
    GameCanvas& canvas_;
    detail::GameBuffer<unsigned, GameLimits::dynamic ? 0 : GameLimits::widgets> handles_;
    unsigned count_{};
    Transform target_{};
    GameLua script_;
    Brush defaults_{};

    unsigned create() {
        if (!handles_.ensure(count_ + 1)) return 0;
        auto* object = canvas_.createObject();
        if (!object) return 0;
        if (defaults_.material[0] && !object->addComponent(defaults_)) {
            (void)canvas_.destroyObject(*object);
            return 0;
        }
        return handles_[count_++] = object->id();
    }

    bool destroy(unsigned id) {
        for (unsigned i = 0; i < count_; ++i) {
            if (handles_[i] != id) continue;
            handles_[i] = handles_[--count_];
            auto* object = canvas_.findObject(id);
            return object && canvas_.destroyObject(*object);
        }
        return false;
    }

    GameCanvas::Object* find(unsigned id) {
        for (unsigned i = 0; i < count_; ++i)
            if (handles_[i] == id) return canvas_.findObject(id);
        return nullptr;
    }

    template<class T>
    static consteval auto name() {
        if constexpr (std::is_same_v<T, Label>) return std::string_view("Label");
        else if constexpr (std::is_same_v<T, Icon>) return std::string_view("Icon");
        else return std::meta::identifier_of(^^T);
    }

    bool visit(unsigned id, const char* type, bool add, auto&& invoke) {
        if (!type) return find(id) != nullptr;
        auto* object = canvas_.findObject(id);
        if (!object) return false;
        bool result = false;
        GameCanvas::eachType([&]<class T> {
            if (name<T>() != type) return;
            auto* component = add ? object->addComponent<T>() : object->getComponent<T>();
            if (component) result = invoke(*component);
        });
        return result;
    }

public:
    explicit LuaScreen(GameCanvas& canvas) : canvas_(canvas) {}
    ~LuaScreen() { (void)close(); }

    [[nodiscard]] Status setMaterial(const char* source) {
        if (script_.active()) return fail("Set the UI material before opening the script");
        const auto length = source ? std::strlen(source) : 0;
        if (length >= sizeof(defaults_.material)) return fail("UI material path too long");
        if (length) std::memcpy(defaults_.material, source, length);
        defaults_.material[length] = 0;
        return {};
    }

    [[nodiscard]] Status open(const char* source, unsigned size) {
        if (script_.active()) return fail("UI script already open");
        PortableLua::Widgets widgets{
            this,
            [](unsigned index) {
                const char* type = nullptr;
                GameCanvas::eachType([&]<class T> {
                    if (!index--) type = std::define_static_string(name<T>());
                });
                return type;
            },
            [](void* p) { return static_cast<LuaScreen*>(p)->create(); },
            [](void* p, unsigned id) { return static_cast<LuaScreen*>(p)->destroy(id); },
            [](void* p, unsigned id, const char* type, bool add) {
                return static_cast<LuaScreen*>(p)->visit(id, type, add, [](auto&) { return true; });
            },
            [](void* p, unsigned id, const char* type, const char* key, double& value, bool write,
               bool* boolean, const char** text, std::size_t* length) {
                auto& screen = *static_cast<LuaScreen*>(p);
                if (key && std::strcmp(key, "material") == 0 && text && length) {
                    auto* object = screen.find(id);
                    if (!object) return false;
                    auto* brush = object->getComponent<Brush>();
                    if (!brush && !write) {
                        *text = "";
                        *length = 0;
                        return true;
                    }
                    if (!brush) brush = object->addComponent<Brush>();
                    return brush && detail::sceneFields<Brush, true>(brush, type, key, value, write, boolean, text, length);
                }
                return screen.visit(id, type, false, [&]<class T>(T& component) {
                    return detail::sceneFields<T, true>(&component, type, key, value, write, boolean, text, length);
                });
            }};
        auto result = script_.open(source, size, target_, widgets);
        if (!result) clear();
        return result;
    }

    template<unsigned N> [[nodiscard]] Status open(const char (&source)[N]) { return open(source, N-1); }
    [[nodiscard]] Status update(float dt) { return script_.update(dt); }
    [[nodiscard]] Status close() {
        auto result = script_.close();
        clear();
        return result;
    }

private:
    void clear() {
        while (count_) destroy(handles_[count_-1]);
    }
};

}
#endif
