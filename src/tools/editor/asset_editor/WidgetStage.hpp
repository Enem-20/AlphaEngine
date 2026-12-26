#pragma once

#include "PanelStage.hpp"
#include <ranges>

namespace Editor {
class WidgetStage {
    using Page = Authoring::CanvasPreview;
    PreviewSource source_;
    std::string code_, event_;
    std::unique_ptr<Page> canvas_;
    std::unique_ptr<PanelStage> panel_;
    unsigned selected_{}, root_{};
    int scroll_{};
    bool testing_{};
    Status reload() {
        event_.clear();
        if (source_.path.extension() == ".json") {
            auto layout = std::make_unique<PanelStage>();
            if (auto status = layout->open(code_); status) {
                panel_ = std::move(layout);
                return {};
            }
        }
        auto next = std::make_unique<Page>();
        auto status =
            source_.path.extension() == ".json" ? next->openJson(code_) : next->open(code_, source_.material);
        if (!status) return status;
        canvas_ = std::move(next);
        return {};
    }
    const auto& items() const { return panel_ ? panel_->items() : canvas_->items(); }
    const Page::Widget* find(unsigned id) const { return panel_ ? panel_->find(id) : canvas_->find(id); }

  public:
    static bool supports(const std::filesystem::path& path) {
        const auto src = project.root / "src";
        auto ui = path.lexically_relative(src / "ui");
        return path == src / "ui.lua" || path.filename().string().ends_with(".ui.json") ||
               (!ui.empty() && *ui.begin() != ".." &&
                (path.extension() == ".lua" || path.extension() == ".json"));
    }
    Status open(PreviewSource source, const DraftSource auto& drafts, Box view, int ordinal = -1) {
        source_ = std::move(source);
        if (auto* draft = drafts.draft(source_.path))
            code_ = draft->text;
        else {
            auto bytes = readDocumentFile(source_.path);
            if (!bytes) return fail(bytes.error());
            code_ = std::move(*bytes);
        }
        if (auto status = reload(); !status) return status;
        if (auto status = panel_ ? panel_->prepare(view) : canvas_->prepare(view); !status) return status;
        if (ordinal >= 0 && ordinal < int(items().size())) root_ = selected_ = items()[ordinal].id;
        return {};
    }
    std::string componentType() const {
        if (!project.lua || source_.path.extension() != ".lua") return {};
        const auto relative = source_.path.lexically_relative(project.root / "src/ui").generic_string();
        if (relative.empty() || relative.contains("..") || relative.contains(':') || relative.contains(';'))
            return {};
        return "UI/" + relative;
    }
    const auto& source() const { return source_; }
    void hierarchy(Surface& ui, int width, int bottom) {
        ui.text({10, 40, width - 20, 27}, "UI hierarchy", 0x93c5f5);
        int rows = std::max(1, (bottom - 70) / 25);
        scroll_ = std::clamp(scroll_ + ui.scroll({0, 70, width, bottom - 70}), 0,
                             std::max(0, int(items().size()) - rows));
        for (int i = scroll_; i < std::min(int(items().size()), scroll_ + rows); ++i) {
            auto& item = items()[i];
            int x = 6;
            for (auto* p = find(item.parent); p && x < width / 3; p = find(p->parent)) x += 12;
            auto title = item.text.empty() ? item.components : item.text;
            if (ui.button({x, 70 + (i - scroll_) * 25, width - x - 5, 23}, title, selected_ == item.id)) {
                selected_ = item.id;
                if (root_ || ui.gestures.twice) root_ = selected_;
            }
        }
    }
    bool inspector(Surface& ui, int x, int w) {
        ui.text({x, 44, w, 24}, "UI Components", 0x93c5f5);
        ui.text({x, 73, w, 23}, source_.path.filename().string());
        if (ui.button({x, 102, w, 24}, "Open source")) return true;
        int y = 144;
        if (auto* item = find(selected_)) {
            auto a = item->area;
            ui.text({x, y, w, 24}, item->text);
            ui.text({x, y + 26, w, 24}, "X " + std::to_string(a.x) + "   Y " + std::to_string(a.y) + "     " +
                                            std::to_string(a.width) + " x " + std::to_string(a.height));
            y += 58;
            for (auto part : std::views::split(std::string_view(item->components), std::string_view(" / "))) {
                ui.fill({x, y, w, 24}, 0x303030);
                ui.text({x + 5, y, w - 10, 24}, std::string_view(part));
                y += 27;
            }
            if (ui.button({x, y + 6, w, 24}, root_ ? "Show all" : "Isolate", root_ != 0))
                root_ = root_ ? 0 : selected_;
        } else
            ui.text({x, y, w, 24}, "Select a UI element", 0xaaaaaa);
        ui.text({x, y + 42, w, 24}, event_, 0x93c5f5);
        return false;
    }
    Status draw(Surface& ui, GameFrame& frame, Box region, Box view, float dt, auto&& available, bool& close) {
        const int x = region.x + 5, y = region.y + 4;
        ui.fill({region.x, region.y, region.w, 31}, 0x303030);
        if (ui.button({x, y, 68, 23}, "Scene")) {
            close = true;
            return {};
        }
        if (ui.button({x + 74, y, 80, 23}, testing_ ? "Stop UI" : "Test UI", testing_)) {
            if (auto status = reload(); !status) return status;
            testing_ = !testing_;
        }
        if (ui.button({x + 160, y, 84, 23}, root_ ? "Show all" : "Isolate", root_ != 0, selected_ != 0))
            root_ = root_ ? 0 : selected_;
        if (region.w > 340 && ui.button({x + 250, y, 68, 23}, "Reset")) {
            if (auto status = reload(); !status) return status;
        }
        if (region.w > 440) ui.text({x + 330, y, region.w - 340, 23}, source_.path.filename().string(), 0x93c5f5);
        if (!frame.fill(region.x, region.y + 31, region.w, region.h - 31, 0x1f2022) ||
            !frame.fill(view.x, view.y, view.w, view.h, 0x30353a))
            return fail("UI preview exceeds the draw budget");
        auto render = [&](auto& page) -> Status {
            if (auto status = page.prepare(view); !status) return status;
            if (!page.find(root_)) root_ = 0;
            if (!page.find(selected_)) selected_ = 0;
            Page::Pointer pointer{int(ui.mouse.x) - view.x, int(ui.mouse.y) - view.y, ui.click(view),
                                  ui.mouse.down, ui.mouse.released};
            if (!ui.mouse.inside) pointer.x = pointer.y = -1;
            if (testing_) {
                if (auto status = page.test(view, pointer, dt, root_); !status) return status;
                if (auto* clicked = page.find(page.clicked())) {
                    selected_ = clicked->id;
                    event_ = "Clicked  " + (clicked->text.empty() ? clicked->components : clicked->text);
                }
            } else if (pointer.pressed) {
                if (auto* hit = page.hit(pointer.x, pointer.y, root_)) {
                    selected_ = hit->id;
                    if (ui.gestures.twice) root_ = selected_;
                } else
                    selected_ = root_;
            }
            if (auto status = page.draw(frame, view, available, root_); !status) return status;
            if (auto* item = page.find(selected_); item && !testing_ && !item->visible.empty()) {
                auto [l, t, w, h] = item->visible;
                ui.outline({view.x + l, view.y + t, w, h}, 0x56ddff);
            }
            return {};
        };
        return panel_ ? render(*panel_) : render(*canvas_);
    }
};
}
