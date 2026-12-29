#pragma once

#include "FloatingWindow.hpp"
#include "FileSelection.hpp"
#include "StudioHost.hpp"
#include "TabDetach.hpp"

namespace Editor {

// A native window is just a presentation target. StudioFiles callbacks and
// document histories must keep the same addresses when a tab moves.
class StudioTabs {
    using Path = std::filesystem::path;
    struct Tab {
        std::string key, title;
        Path source;
        StudioHost host;
        FloatingWindow window;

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
    TabDetach drag_;
    int first_{};
    bool reveal_{};

    Status select(Tab* tab) {
        if (tab)
            if (auto status = tab->window.dock(); !status) return status;
        selected_ = tab;
        reveal_ = true;
        return {};
    }
    Status detach(Runtime& runtime, Tab& tab) {
        if (auto status = tab.window.open(runtime, tab.title, 1280, 800); !status) return status;
        if (selected_ == &tab) selected_ = nullptr;
        return {};
    }
    Status strip(Surface& ui, Runtime& runtime, bool blocked, auto&& leave) {
        const int count = int(tabs_.size());
        const int y = ui.height - 30;
        const int available = ui.width - 200;
        const bool scroll = count * 155 > available;
        const int slots = scroll ? std::max(1, (available - 54) / 155) : count;
        const int limit = count - slots;
        if (std::exchange(reveal_, false) && selected_) {
            auto it = std::ranges::find(tabs_, selected_, [](auto& tab) { return tab.get(); });
            int i = int(it - tabs_.begin());
            first_ = std::clamp(first_, i - slots + 1, i);
        }
        const Box area{0, y, ui.width, 30};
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
        int clicked = -1;
        for (int i = 0; i < slots; ++i) {
            const int index = i + first_;
            auto& tab = *tabs_[index];
            Box box{(scroll ? 142 : 115) + i*155, y+3, 152, 25};
            if (enabled && !tab.window.active()) drag_.begin(ui, box, index, area);
            if (ui.button(box, tab.host.dirty() ? "* " + tab.title : tab.title, selected_ == &tab, enabled))
                clicked = index;
            if (tab.window.active()) ui.outline({box.x+139, y+6, 9, 8}, Palette::heading);
        }
        if (!enabled) drag_.cancel();
        int detached = drag_.update(ui);
        const bool button = ui.button({ui.width-82, y+3, 78,25}, "Detach", false, selected_ && enabled);
        // Keep the press that changed documents out of both documents.
        if (ui.hover(area) || detached >= 0) {
            ui.mouse.inside = ui.mouse.pressed = ui.mouse.down = false;
            ui.gestures.pressed = ui.gestures.held = 0;
            ui.gestures.wheel = ui.gestures.horizontal = 0;
            ui.gestures.rows = ui.gestures.columns = 0;
        }
        ui.height = y;
        if (button) return detach(runtime, *selected_);
        if (workspace) return select(nullptr);
        if ((clicked >= 0 || detached >= 0) && !selected_ && !leave()) {
            drag_.cancel();
            return {};
        }
        if (detached >= 0 && detached < count) return detach(runtime, *tabs_[detached]);
        if (clicked >= 0) return select(tabs_[clicked].get());
        return {};
    }

  public:
    bool active() const { return selected_ && selected_->host.active(); }
    bool dirty() const { return active() && selected_->host.dirty(); }
    void workspace() {
        selected_ = nullptr;
        drag_.cancel();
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
        tabs_.push_back(std::move(next));
        return select(tabs_.back().get());
    }
    Status begin(Surface& ui, Runtime& runtime, float dt, bool blocked, auto&& leave) {
        if (tabs_.empty()) return {};
        if (!active()) selected_ = nullptr;
        if (std::erase_if(tabs_, [](auto& tab) { return !tab->host.active(); })) drag_.cancel();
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
        return strip(ui, runtime, blocked, leave);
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
