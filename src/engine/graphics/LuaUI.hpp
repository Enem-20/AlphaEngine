#pragma once

#include <Alpha/Engine/GameLua.hpp>
#include <Alpha/Engine/WidgetTree.hpp>

#if ALPHA_PORTABLE_LUA && (ALPHA_HAS_STATIC_REFLECTION || ALPHA_DOCUMENT_FORMATS)
namespace Alpha::Engine::UI {

class LuaScreen {
    WidgetTree tree_;
    Transform target_{};
    GameLua script_;
public:
    explicit LuaScreen(GameCanvas& canvas) : tree_(canvas) {}
#if ALPHA_EDITOR
    friend class LiveScreen;
    void palettes(std::span<const WidgetStyle> colors) { tree_.previewStyles = colors; }
#endif
#if !ALPHA_PS1
    int ordinal(unsigned id) { return tree_.ordinal(id); }
#endif
    bool owns(unsigned id) { return tree_.find(id) != nullptr; }
    GameCanvas::Object* find(std::string_view key) { return tree_.widget(key); }
    bool publish(std::string_view name) { return tree_.publish(name); }
    ~LuaScreen() { (void)close(); }

    [[nodiscard]] Status setMaterial(const char* source) {
        if (script_.active()) return fail("Set the UI material before opening the script");
        return tree_.setMaterial(source);
    }

#if ALPHA_HAS_STATIC_REFLECTION
    [[nodiscard]] Status open(const char* source, unsigned size, PortableLua::SourcePath path = {},
                              const PortableLua::LiveState* checkpoint = nullptr) {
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
                auto* target = static_cast<WidgetTree*>(p)->access(id);
                return target && target->component(id, type, add);
            },
            [](void* p, unsigned id, const char* type, const char* key, double& value, bool write,
               bool* boolean, const char** text, std::size_t* length) {
                auto* target = static_cast<WidgetTree*>(p)->access(id);
                if (!target) return false;
#if !ALPHA_PS1 || ALPHA_WIDGET_TWEENS
                if (write && boolean && !*boolean && key && std::string_view(key).starts_with("tween"))
                    return target->tween(id, key, value);
#endif
                if (write && text && *text && length && key) {
                    if (!std::strcmp(key, "readFrom") || !std::strcmp(key, "writeTo"))
                        return target->bind(id, type, *key == 'w', {*text, *length});
                    if (!std::strcmp(key, "attachTo"))
                        return target->attach(id, std::string_view(*text, *length));
                    if (!std::strcmp(key, "checkTheme"))
                        return target->applyStyle({*text, *length}, [](const auto&) {});
                    if (!std::strcmp(key, "theme"))
                        return target->style(id, {*text, *length});
                    if (!std::strcmp(key, "style"))
                        return target->style(id, {}, {*text, *length});
                }
                return target->field(id, type, key, value, write, boolean, text, length);
            }};
        static constexpr PortableLua::WidgetLinks links{
            [](void* p, const char* screen, const char* key) {
                auto* item = static_cast<WidgetTree*>(p)->widget(screen, key ? key : "");
                return item ? item->id() : 0u;
            },
            [](void* p, unsigned id, const char* key) { return static_cast<WidgetTree*>(p)->name(id, key); },
            [](void* p, const char* key) { return static_cast<WidgetTree*>(p)->publish(key); },
            [](void* p, unsigned id, unsigned parent) { return static_cast<WidgetTree*>(p)->attach(id, parent); }};
        WidgetTree::Mount mount(tree_);
        auto result = script_.open(source, size, target_, widgets, 256 * 1024, &links, path, checkpoint);
        if (result && !mount.finish()) {
            (void)close();
            return fail("Invalid UI column");
        }
        if (!result) tree_.clear();
        return result;
    }
#else
    [[nodiscard]] Status open(const char* source, unsigned size, PortableLua::SourcePath path = {});
#endif

    template<unsigned N> [[nodiscard]] Status open(const char (&source)[N]) { return open(source, N-1); }
#if !ALPHA_PS1 || ALPHA_WIDGET_TWEENS
    [[nodiscard]] Status update(float dt) {
        if (auto s = script_.update(dt); !s) return s;
        return tree_.animate(dt);
    }
#else
    [[nodiscard]] Status update(float dt) { return script_.update(dt); }
#endif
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
#if ALPHA_PS1
    return screen.open(source, size);
#else
    return screen.open(source, size, {"src/", "ui.lua"});
#endif
}
#endif

}
#endif
