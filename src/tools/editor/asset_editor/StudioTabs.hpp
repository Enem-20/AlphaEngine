#pragma once

#include "FloatingWindow.hpp"
#include "FileSelection.hpp"
#include "StudioHost.hpp"
#include "DockDrag.hpp"
#include "DockViewport.hpp"

namespace Editor {

// A native window is just a presentation target. StudioFiles callbacks and
// document histories must keep the same addresses when a tab moves.
class StudioTabs {
    using Path = std::filesystem::path;
    struct Tab {
        std::string id, key, title;
        Path source;
        StudioHost host;
        FloatingWindow window;
        DockViewport viewport;
        bool inPanel{};

        bool owns(const Path& path) const {
            return !path.empty() && key != "VersionStudio" &&
                   (source == path || host.editPath() == path);
        }
        void name(std::string_view type, const Path& file) {
            key = type;
            source = file;
            if (type == "VersionStudio") title = "Version Control";
            else if (!file.empty()) title = file.filename().string();
            else title = type.substr(0, type.size() - std::string_view("Studio").size());
        }
    };
    std::vector<std::unique_ptr<Tab>> tabs_;
    Tab* selected_{};
    unsigned serial_{};
    std::string requested_;
    int first_{};
    bool reveal_{};

    Tab* find(std::string_view id) const {
        for (const auto& tab : tabs_)
            if (tab->id == id && tab->host.active()) return tab.get();
        return nullptr;
    }
    Status select(Tab* tab) {
        if (tab)
            if (auto status = tab->window.dock(); !status) return status;
        if (tab && tab->inPanel) {
            requested_ = tab->id;
            selected_ = nullptr;
            return {};
        }
        selected_ = tab;
        reveal_ = true;
        return {};
    }
    Status detach(Runtime& runtime, Tab& tab) {
        if (auto status = tab.window.open(runtime, tab.title, 1280, 800); !status) return status;
        if (selected_ == &tab) selected_ = nullptr;
        return {};
    }
    Status strip(Surface& ui, Runtime& runtime, bool blocked, auto&& leave, DockDrag* drag) {
        const int count = int(std::ranges::count(tabs_, false, &Tab::inPanel));
        const int y = ui.height - 30;
        const int available = ui.width - 200;
        const bool scroll = count * 155 > available;
        const int slots = scroll ? std::max(1, (available - 54) / 155) : count;
        const int limit = count - slots;
        if (std::exchange(reveal_, false) && selected_) {
            int i{};
            for (const auto& tab : tabs_) {
                if (tab.get() == selected_) break;
                if (!tab->inPanel) ++i;
            }
            first_ = std::clamp(first_, i - slots + 1, i);
        }
        const Box area{0, y, ui.width, 30};
        if (drag) drag->target(DockSite::Workspace, area);
        ui.fill(area, Palette::panel);
        ui.separator({0, y, ui.width, 1});
        const bool enabled = !blocked && !writing();
        const bool workspace = ui.button({4, y+3, 107, 25}, "Workspace", !selected_, enabled);
        if (scroll) {
            if (ui.button({115,y+3,24,25}, "<", false, enabled && first_ > 0)) --first_;
            if (ui.button({ui.width-110,y+3,24,25}, ">", false, enabled && first_ < limit)) ++first_;
            if (enabled && area.contains(ui.gestures.wheelX, ui.gestures.wheelY))
                first_ -= ui.gestures.rows;
        }
        first_ = std::clamp(first_, 0, limit);
        Tab* clicked{};
        int visible = -first_;
        for (auto& entry : tabs_) {
            auto& tab = *entry;
            if (tab.inPanel) continue;
            const int i = visible++;
            if (i < 0 || i >= slots) continue;
            Box box{(scroll ? 142 : 115) + i*155, y+3, 152, 25};
            if (enabled && drag) drag->tab(DockSite::Workspace, tab.id, box, tab.title);
            if (ui.button(box, tab.host.dirty() ? "* " + tab.title : tab.title, selected_ == &tab, enabled))
                clicked = &tab;
            if (tab.window.active()) ui.outline({box.x+139, y+6, 9, 8}, Palette::heading);
        }
        if (!count) ui.text({122, y+3, ui.width-130, 25}, "Drop a tool tab here to open it full size", Palette::muted);
        const bool button = selected_ && ui.button({ui.width-82, y+3, 78,25}, "Detach", false, enabled);
        // Keep the press that changed documents out of both documents.
        if (ui.hover(area)) {
            ui.mouse.inside = ui.mouse.pressed = ui.mouse.down = false;
            ui.gestures.pressed = ui.gestures.held = 0;
            ui.gestures.wheel = ui.gestures.horizontal = 0;
            ui.gestures.rows = ui.gestures.columns = 0;
        }
        ui.height = y;
        if (button) return detach(runtime, *selected_);
        if (workspace) return select(nullptr);
        if (clicked && !selected_ && !leave()) {
            if (drag) drag->cancel();
            return {};
        }
        if (clicked) return select(clicked);
        return {};
    }

  public:
    bool active() const { return selected_ && selected_->host.active(); }
    bool dirty() const { return active() && selected_->host.dirty(); }
    void workspace() { selected_ = nullptr; }
    std::string takeRequest() { return std::exchange(requested_, {}); }
    std::string_view title(std::string_view id) const {
        if (auto* tab = find(id)) return tab->title;
        return {};
    }
    bool detached(std::string_view id) const {
        auto* tab = find(id);
        return tab && tab->window.active();
    }
    bool dirty(std::string_view id) const {
        auto* tab = find(id);
        return tab && tab->host.dirty();
    }
    Status detach(Runtime& runtime, std::string_view id) {
        if (auto* tab = find(id)) return detach(runtime, *tab);
        return fail("The tool has closed");
    }
    Status place(std::string_view id, bool panel, std::string_view before = {}) {
        auto* tab = find(id);
        if (!tab) return fail("The tool has closed");
        if (auto s = tab->window.dock(); !s) return s;
        tab->inPanel = panel;
        selected_ = panel ? nullptr : tab;
        if (!panel) {
            auto at = std::ranges::find(tabs_, id, &Tab::id);
            auto dest = std::ranges::find(tabs_, before, &Tab::id);
            if (at < dest) std::rotate(at, at+1, dest);
            else if (dest < at) std::rotate(dest, at, at+1);
            reveal_ = true;
        }
        return {};
    }
    bool drawPanel(std::string_view id, Surface& ui, Box body, const std::vector<TextInput::Input>& input,
                   Window* keys, float dt, Runtime& runtime) {
        auto* tab = find(id);
        if (!tab || !tab->inPanel || tab->window.active()) return false;
        auto& frame = runtime.draw();
        tab->viewport.draw(ui, body, frame, [&] { tab->host.draw(ui, input, keys, dt, frame, &runtime); });
        return tab->host.typing();
    }
    bool typing() const { return active() && selected_->host.typing(); }
    bool has(std::string_view key, const Path& file = {}) const {
        return std::ranges::any_of(tabs_, [&](auto& tab) {
            return tab->key == key && tab->host.active() && (file.empty() || tab->owns(file));
        });
    }
    bool writing() const {
        return std::ranges::any_of(tabs_, [](auto& tab) { return tab->host.writing(); });
    }
    bool contains(const Path& path) const {
        return std::ranges::any_of(tabs_, [&](auto& tab) {
            if (tab->key == "VersionStudio" || !tab->host.active()) return false;
            return FileSelection::contains(path, tab->source) || FileSelection::contains(path, tab->host.editPath());
        });
    }
    bool owns(const Path& path, const StudioHost* except = nullptr, bool dirtyOnly = false) const {
        return std::ranges::any_of(tabs_, [&](auto& tab) {
            return &tab->host != except && tab->host.active() && tab->owns(path) && (!dirtyOnly || tab->host.dirty());
        });
    }
    Status open(std::string_view key, const Path& file, std::span<const ComponentSource> types,
                std::function<bool(const Path&)> modified, std::shared_ptr<const PlayApi> module = {},
                Document* document = nullptr, Vcs::FileIntent intent = {}) {
        for (auto& tab : tabs_) {
            if (tab->key != key || !tab->host.active()) continue;
            if (key != "VersionStudio" && !(file.empty() ? tab->source.empty() : tab->owns(file))) continue;
            if (auto s = select(tab.get()); !s) return s;
            if (key == "VersionStudio" && (!file.empty() || intent.action != Vcs::FileAction::None))
                return tab->host.review(file, std::move(intent));
            return {};
        }
        auto next = std::make_unique<Tab>();
        const bool versions = key == "VersionStudio";
        if (versions) next->host.inUse([this](const Path& path) { return owns(path); });
        auto inUse = [this, self = &next->host, check = std::move(modified), versions](const Path& path) {
            return (check && check(path)) || owns(path, self, versions);
        };
        if (auto s = next->host.open(key, file, types, std::move(inUse), std::move(module), document,
                                     std::move(intent)); !s) return s;
        next->name(key, file);
        next->id = "tool:" + std::to_string(++serial_);
        tabs_.push_back(std::move(next));
        return select(tabs_.back().get());
    }
    Status begin(Surface& ui, Runtime& runtime, float dt, bool blocked, auto&& leave, DockDrag* drag = nullptr) {
        if (tabs_.empty()) return {};
        if (!active()) selected_ = nullptr;
        if (std::erase_if(tabs_, [](auto& tab) { return !tab->host.active(); }) && drag) drag->cancel();
        if (tabs_.empty()) return {};
        for (auto& entry : tabs_) {
            auto& tab = *entry;
            if (&tab == selected_) continue;
            if (!tab.window.active()) {
                if (auto s = tab.window.dock(); !s) return s;
                tab.host.poll();
                continue;
            }
            tab.window.style(ui);
            auto status = tab.window.draw(dt, [&](Surface& view, Window* keys, const auto& events, GameFrame& frame) {
                if (blocked || (writing() && !tab.host.writing())) {
                    view.mouse = {};
                    view.gestures = {};
                    tab.host.draw(view, {}, nullptr, dt, frame, &runtime);
                } else tab.host.draw(view, events, keys, dt, frame, &runtime);
                tab.window.listen(tab.host.typing());
                if (!tab.host.active()) (void)tab.window.dock();
            });
            if (!status) {
                (void)tab.window.dock();
                return status;
            }
        }
        return strip(ui, runtime, blocked, leave, drag);
    }
    void draw(Surface& ui, const std::vector<TextInput::Input>& input, Window* window, float dt,
              GameFrame& frame, Runtime* runtime) {
        selected_->host.draw(ui, input, window, dt, frame, runtime);
        if (!selected_->host.active()) selected_ = nullptr;
    }
    auto changes() {
        std::set<Path> changed;
        for (auto& tab : tabs_) changed.merge(tab->host.changes());
        return changed;
    }
    Path takeCheckout() {
        for (auto& tab : tabs_)
            if (auto path = tab->host.takeCheckout(); !path.empty()) return path;
        return {};
    }
};
} // namespace Editor
