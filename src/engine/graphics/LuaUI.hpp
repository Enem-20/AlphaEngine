#pragma once

#include <Alpha/Engine/GameLua.hpp>
#include <Alpha/Engine/WidgetTree.hpp>

#if ALPHA_PORTABLE_LUA && ALPHA_HAS_STATIC_REFLECTION
namespace Alpha::Engine::UI {

class LuaScreen {
    WidgetTree tree_;
    Transform target_{};
    GameLua script_;
public:
    explicit LuaScreen(GameCanvas& canvas) : tree_(canvas) {}
#if ALPHA_EDITOR
    void palettes(std::span<const WidgetStyle> colors) { tree_.previewStyles = colors; }
#endif
#if !ALPHA_PS1
    int ordinal(unsigned id) { return tree_.ordinal(id); }
#endif
    bool owns(unsigned id) { return tree_.find(id) != nullptr; }
    ~LuaScreen() { (void)close(); }

    [[nodiscard]] Status setMaterial(const char* source) {
        if (script_.active()) return fail("Set the UI material before opening the script");
        return tree_.setMaterial(source);
    }

    [[nodiscard]] Status open(const char* source, unsigned size) {
        if (script_.active()) return fail("UI script already open");
        PortableLua::Widgets widgets{
            &tree_,
            [](unsigned index) {
                if (!index--) return "Column";
                const char* type = nullptr;
                GameCanvas::eachType([&]<class T> {
                    if (!index--) type = std::define_static_string(WidgetSchema::name<T>());
                });
                return type;
            },
            [](void* p) { return static_cast<WidgetTree*>(p)->create(); },
            [](void* p, unsigned id) { return static_cast<WidgetTree*>(p)->destroy(id); },
            [](void* p, unsigned id, const char* type, bool add) {
                return static_cast<WidgetTree*>(p)->component(id, type, add);
            },
            [](void* p, unsigned id, const char* type, const char* key, double& value, bool write,
               bool* boolean, const char** text, std::size_t* length) {
                if (write && text && *text && length && key) {
                    if (!std::strcmp(key, "checkTheme"))
                        return static_cast<WidgetTree*>(p)->applyStyle({*text, *length}, [](const auto&) {});
                    if (!std::strcmp(key, "theme"))
                        return static_cast<WidgetTree*>(p)->style(id, {*text, *length});
                    if (!std::strcmp(key, "style"))
                        return static_cast<WidgetTree*>(p)->style(id, {}, {*text, *length});
                }
                return static_cast<WidgetTree*>(p)->field(id, type, key, value, write, boolean, text, length);
            }};
        WidgetTree::Mount mount(tree_);
        auto result = script_.open(source, size, target_, widgets);
        if (result && !mount.finish()) {
            (void)close();
            return fail("Invalid UI column");
        }
        if (!result) tree_.clear();
        return result;
    }

    template<unsigned N> [[nodiscard]] Status open(const char (&source)[N]) { return open(source, N-1); }
    [[nodiscard]] Status update(float dt) { return script_.update(dt); }
    [[nodiscard]] Status close() {
        auto result = script_.close();
        tree_.clear();
        return result;
    }

};

#if ALPHA_SCREEN
const char* hudSource(unsigned& size);

[[nodiscard]] inline Status openHud(LuaScreen& screen) {
    unsigned size{};
    const char* source = hudSource(size);
    return screen.open(source, size);
}
#endif

}
#endif
