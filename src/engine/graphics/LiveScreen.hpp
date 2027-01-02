#pragma once

#if ALPHA_PLAY_MODULE && ALPHA_EDITOR && !ALPHA_PS1
#include <Alpha/Engine/LuaUI.hpp>
#include <Alpha/Engine/JsonUI.hpp>
#include <Alpha/Engine/LiveWidgets.hpp>
#include <memory>
#include <span>
#include <vector>

namespace Alpha::Engine::UI {
// Play owns the VM and the widget tree together. A candidate remains private
// until every instance of the changed file accepts the new definition.
class LiveScreen {
    std::string path_, material_;
    std::unique_ptr<LuaScreen> lua_;
    std::unique_ptr<JsonScreen> json_;
    bool checkedUpdate_{};

    WidgetTree* tree() const {
        if (lua_) return &lua_->tree_;
        return json_ ? &json_->tree_ : nullptr;
    }
    void allocate(GameCanvas& canvas) {
        if (path_.ends_with(".json")) json_ = std::make_unique<JsonScreen>(canvas);
        else lua_ = std::make_unique<LuaScreen>(canvas);
    }
    Status mount(std::string_view source, PortableLua::LiveState previous) {
        if (source.empty() || source.size() > 16 * 1024 * 1024) return fail("Invalid UI source size");
        if (json_) {
            if (auto s = json_->setMaterial(material_.c_str()); !s) return s;
            return json_->open(source);
        }
        if (auto s = lua_->setMaterial(material_.c_str()); !s) return s;
        if (auto s = lua_->open(source.data(), unsigned(source.size()), {"", path_.c_str()}, &previous); !s)
            return s;
        // The script may set defaults unconditionally in Awake/Start.
        if (previous.size) return lua_->script_.mergeLiveState(previous);
        return {};
    }

  public:
    explicit LiveScreen(std::string path, const char* material = nullptr)
        : path_(std::move(path)), material_(material ? material : "") {}
    bool matches(std::string_view path) const { return path_ == path; }
    Status open(GameCanvas& canvas, std::string_view source) {
        if (tree()) return fail("UI already open");
        allocate(canvas);
        return mount(source, {});
    }
    Status update(float dt) {
        if (json_) return json_->update(dt);
        if (!lua_ || std::exchange(checkedUpdate_, false)) return {};
        return lua_->update(dt);
    }
    static Result<unsigned> reload(GameCanvas& canvas, std::span<LiveScreen* const> current,
                                   std::string_view source, float dt) {
        if (current.empty()) return 0;
        std::vector<LiveScreen> next;
        next.reserve(current.size());
        LiveWidgets transaction(canvas);
        for (auto* screen : current) {
            auto& candidate = next.emplace_back(screen->path_, screen->material_.c_str());
            candidate.allocate(canvas);
            transaction.replace(screen->tree(), *candidate.tree());
        }
        auto status = transaction.run([&]() -> Status {
            std::vector<unsigned char> data;
            for (std::size_t i = 0; i < current.size(); ++i) {
                PortableLua::LiveState snapshot{};
                if (auto& old = current[i]->lua_) {
                    data.resize(std::max(256u * 1024u, GameLua::capacity()));
                    auto saved = old->script_.saveState(data.data(), unsigned(data.size()));
                    if (!saved) return fail(saved.error());
                    snapshot = {data.data(), *saved};
                }
                if (auto s = next[i].mount(source, snapshot); !s) return s;
            }
            for (auto& candidate : next) {
                if (!candidate.lua_) continue;
                if (auto s = candidate.update(dt); !s) return s;
                candidate.checkedUpdate_ = true;
            }
            return {};
        });
        if (!status) return fail(status.error());
        for (std::size_t i = 0; i < current.size(); ++i) std::swap(*current[i], next[i]);
        return unsigned(current.size());
    }
};
}
#endif
