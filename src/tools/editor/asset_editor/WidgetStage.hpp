#pragma once

#include "WidgetIsolation.hpp"
#include "StageField.hpp"
#include "WidgetDrag.hpp"
#include "WidgetFields.hpp"

namespace Editor {
class WidgetStage {
    using Page = Authoring::CanvasPreview;
    PreviewSource source_;
    std::string code_, event_;
    std::unique_ptr<Page> canvas_;
    std::unique_ptr<PanelStage> panel_;
    unsigned selected_{}, root_{};
    int scroll_{};
    bool testing_{}, mapped_{}, layoutOnly_{};
    void mapSource() {
        model_.load(code_, source_.path.extension() == ".lua", bool(panel_));
        mapped_ = !panel_ && model_.matches(*canvas_);
    }
    WidgetSource model_;
    WidgetDrag drag_;
    WidgetIsolation isolation_;
    PreviewContext context_;
    int row_{-1}, preset_{}, kind_{}, offset_{};
    Box view_{};
    std::function<void(const std::string&)> publish_;
    int index(unsigned id) const {
        auto* item = find(id);
        return !item || (!panel_ && !mapped_) ? -1 : panel_ ? model_.index(item->text) : canvas_->ordinal(id);
    }
    float scale() const {
        if (panel_) return panel_->scale();
        auto w = model_.number(0, "referenceWidth"), h = model_.number(0, "referenceHeight");
        return w > 0 && h > 0 ? float(std::min(view_.w / w, view_.h / h)) : 1;
    }
    Status reload() {
        event_.clear();
        if (source_.path.extension() == ".json") {
            auto layout = std::make_unique<PanelStage>();
            if (auto status = layout->open(code_); status) {
                if (auto result = layout->prepare(view_); !result) return result;
                canvas_.reset();
                panel_ = std::move(layout);
                return {};
            }
        }
        auto next = std::make_unique<Page>();
        auto status = source_.path.extension() == ".json" ? next->openJson(code_, source_.material)
                                                          : next->open(code_, source_.material);
        if (!status) return status;
        if (auto result = next->prepare(view_); !result) return result;
        panel_.reset();
        canvas_ = std::move(next);
        return {};
    }

  public:
    const std::vector<Page::Widget>& items() const { return panel_ ? panel_->items() : canvas_->items(); }

  private:
    const Page::Widget* find(unsigned id) const { return panel_ ? panel_->find(id) : canvas_->find(id); }

  public:
    StageField field;
    void bind(auto fn) { publish_ = std::move(fn); }
    bool cancel() {
        if (field.cancel()) return true;
        if (drag_.dragging() || row_ >= 0) {
            drag_.cancel();
            row_ = -1;
            return true;
        }
        if (testing_) {
            testing_ = false;
            (void)reload();
            return true;
        }
        return false;
    }
    Status change(Result<std::string> next, bool publish = true) {
        if (!next) return fail(next.error());
        if (code_ == *next) return {};
        code_.swap(*next);
        if (auto result = reload(); !result) {
            code_.swap(*next);
            return result;
        }
        testing_ = false;
        mapSource();
        if (publish && publish_) publish_(code_);
        return {};
    }
    void commit(Result<std::string> next, bool structure = false) {
        if (auto result = change(std::move(next)); !result)
            field.error = result.error();
        else {
            if (structure) root_ = selected_ = 0;
            field.error.clear();
            event_ = "Modified";
        }
    }
    static bool supports(const std::filesystem::path& path) {
        const auto src = project.root / "src";
        auto ui = path.lexically_relative(src / "ui");
        return path == src / "ui.lua" || path.filename().string().ends_with(".ui.json") ||
               (!ui.empty() && *ui.begin() != ".." &&
                (path.extension() == ".lua" || path.extension() == ".json"));
    }
    Status open(PreviewSource source, const CodeDocument& document, Box view, int ordinal = -1) {
        source_ = std::move(source);
        view_ = view;
        if (source_.path != document.path) return fail("UI source changed");
        code_ = document.text;
        if (auto status = reload(); !status) return status;
        mapSource();
        if (ordinal >= 0 && ordinal < int(items().size())) root_ = selected_ = items()[ordinal].id;
        return {};
    }
    std::string componentType() const {
        if (!project.lua || panel_) return {};
        const auto relative = source_.path.lexically_relative(project.root / "src/ui").generic_string();
        if (relative.empty() || relative.contains("..") || relative.contains(':') || relative.contains(';'))
            return {};
        return "UI/" + relative;
    }
    const auto& source() const { return source_; }
    void hierarchy(Surface& ui, int width, int bottom) {
        ui.text({10, 40, width - 20, 27}, "UI hierarchy", 0x93c5f5);
        int rows = std::max(1, (bottom - 130) / 25);
        if (!testing_ && mapped_ && model_.valid(0)) {
            const auto& types = WidgetFields::controls();
            if (ui.button({5, bottom - 55, width / 2 - 6, 23}, types[kind_]))
                kind_ = (kind_ + 1) % types.size();
            if (ui.button({width / 2, bottom - 55, width / 2 - 4, 23}, "+ Child"))
                commit(model_.add(selected_ ? index(selected_) : 0, std::string(types[kind_])), true);
            if (ui.button({5, bottom - 29, width - 10, 23}, "Delete subtree", false, index(selected_) > 0))
                commit(model_.remove(index(selected_)), true);
        }
        scroll_ = std::clamp(scroll_ + ui.scroll({0, 70, width, bottom - 70}), 0,
                             std::max(0, int(items().size()) - rows));
        for (int i = scroll_; i < std::min(int(items().size()), scroll_ + rows); ++i) {
            auto& item = items()[i];
            int x = 6;
            for (auto* p = find(item.parent); p && x < width / 3; p = find(p->parent))
                x += 12;
            auto title = item.text.empty() ? item.components : item.text;
            Box box{x, 70 + (i - scroll_) * 25, width - x - 5, 23};
            if (ui.button(box, title, selected_ == item.id)) {
                if (!testing_) row_ = index(item.id);
                offset_ = 0;
                selected_ = item.id;
                if (root_ || ui.gestures.twice) root_ = selected_;
            }
            if (row_ >= 0 && ui.hover(box) && row_ != index(item.id)) {
                bool before = !panel_ && ui.mouse.y < box.y + 8;
                ui.outline({box.x, box.y, box.w, before ? 3 : box.h}, 0x56ddff);
                if (ui.mouse.released) {
                    commit(model_.move(std::exchange(row_, -1), index(item.id), before, item.text), true);
                    return;
                }
            }
        }
        if (!ui.mouse.down || ui.mouse.released) row_ = -1;
    }
    bool inspector(Surface& ui, int x, int w) {
        ui.text({x, 44, w, 24}, "UI Components", 0x93c5f5);
        ui.text({x, 73, w, 23}, source_.path.filename().string());
        if (ui.button({x, 102, w, 24}, "Open source")) return true;
        auto* item = find(selected_);
        int id = index(selected_);
        ui.text({x, 130, w, 22}, !field.error.empty() ? field.error : event_,
                field.error.empty() ? 0x93c5f5 : 0xff9070);
        if (!item) {
            ui.text({x, 158, w, 25}, "Select a UI element");
            return false;
        }
        ui.text({x, 157, w, 23}, item->components, 0x93c5f5);
        if (testing_ || !model_.valid(id)) {
            ui.text({x, 182, w, 25}, testing_ ? "Testing UI" : "Generated by script");
            return false;
        }
        int rows = std::max(1, (ui.height - 253) / 26);
        offset_ = std::max(0, offset_ + ui.scroll({x, 184, w, rows * 26}));
        int count = 0;
        auto prop = [&](std::string key, std::string fallback = "") {
            int row = count++ - offset_;
            if (row < 0 || row >= rows) return;
            StageField::Options options;
            auto type = StageField::Type::Text;
            if (WidgetFields::flag(key, model_.named())) {
                type = StageField::Type::Flag;
                fallback = key == "interactable" || key == "visible" || model_.named() ? "true" : "false";
            } else if (WidgetFields::color(key, model_.named())) {
                type = StageField::Type::Color;
            } else if (key == "align") {
                fallback = model_.named() ? "1" : "center";
                options = {{"Left", model_.named() ? "1" : "left"},
                           {"Center", model_.named() ? "2" : "center"},
                           {"Right", model_.named() ? "4" : "right"}};
            } else if (key == "anchor") {
                fallback = "center";
                for (auto name : UI::PanelStyle::names)
                    options.emplace_back(name, name);
            }
            field.draw(
                ui, {x, 184 + row * 26, w, 23}, key, model_.value(id, key, fallback),
                [this, id, key](std::string value) { return change(model_.patch(id, {{key, value}})); }, type,
                std::move(options));
        };
        WidgetFields::each(model_, id, prop);
        offset_ = std::min(offset_, std::max(0, count - rows));
        return false;
    }
    template <class Render = std::nullptr_t>
    Status draw(Surface& ui, GameFrame& frame, Box region, Box view, float dt, auto&& available, bool& close,
                Render preview = nullptr) {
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
        if (region.w > 340) {
            Box mode{x + 250, y, 68, 23};
            if (panel_) {
                if (ui.button(mode, "Layout", layoutOnly_)) layoutOnly_ = !layoutOnly_;
            } else if (ui.button(mode, "Reset")) {
                if (auto status = reload(); !status) return status;
            }
        }
        static constexpr const char* presets[] = {"Scene fit", "320 x 240", "640 x 480", "16 : 9", "9 : 16"};
        if (region.w > 425 && ui.button({x + 322, y, 96, 23}, presets[preset_])) preset_ = (preset_ + 1) % 5;
        if (preset_) {
            int w = preset_ == 1 ? 320 : preset_ == 2 ? 640 : preset_ == 3 ? 1920 : 1080;
            int h = preset_ == 1 ? 240 : preset_ == 2 ? 480 : preset_ == 3 ? 1080 : 1920;
            float factor = std::clamp(std::min(float(region.w - 10) / w, float(region.h - 36) / h), 0.f, 1.f);
            int a = std::max(1, int(w * factor)), b = std::max(1, int(h * factor));
            view = {region.x + (region.w - a) / 2, region.y + 31 + (region.h - 31 - b) / 2, a, b};
        }
        view_ = view;
        if (region.w > 515 && (!panel_ || region.w > 716))
            ui.text({x + 425, y, 105, 23}, std::to_string(view.w) + " x " + std::to_string(view.h));
        std::optional<Result<std::string>> pending;
        if (!frame.fill(region.x, region.y + 31, region.w, region.h - 31, 0x1f2022) ||
            !frame.fill(view.x, view.y, view.w, view.h, 0x30353a))
            return fail("UI preview exceeds the draw budget");
        if (!find(root_)) root_ = 0;
        auto* subject = find(root_);
        auto previousInteraction = isolation_.interaction();
        isolation_.begin(ui, region, view, root_, panel_.get(), context_, subject && subject->interactive,
                         testing_, layoutOnly_);
        auto render = [&](auto& page) -> Status {
            bool projected = false;
            const auto start = frame.frame().count;
            if constexpr (!std::is_same_v<Render, std::nullptr_t>) {
                if (panel_ && !layoutOnly_) {
                    context_.regions.clear();
                    context_.spans.clear();
                    auto pointer = isolation_.pointer(ui);
                    context_.interactive =
                        testing_ && (!root_ || (pointer.inside && panel_->hit(int(pointer.x) - view.x,
                                                                              int(pointer.y) - view.y, root_)));
                    context_.dt = dt;
                    int left = region.w > 716 ? 530 : 425;
                    auto original = ui.mouse;
                    if (context_.interactive && root_) ui.mouse = pointer;
                    projected =
                        preview(source_.path, code_, view, Box{x + left, y, region.w - left - 6, 23}, context_);
                    ui.mouse = original;
                }
            }
            bool inactive = false;
            if (projected && root_ && context_.regions.empty()) {
                frame.filterFrom(start, [](auto&) { return false; });
                projected = false;
            }
            if (projected && !context_.regions.empty()) {
                panel_->projectBounds(view, context_, int(ui.mouse.x) - view.x, int(ui.mouse.y) - view.y,
                                      root_);
                if (root_ && !panel_->count()) {
                    frame.filterFrom(start, [](auto&) { return false; });
                    projected = false;
                    inactive = true;
                }
            }
            if (!projected || context_.regions.empty()) {
                if (auto status = page.prepare(view); !status) return status;
            }
            if (!page.find(selected_)) selected_ = 0;
            auto area = [&](auto& item) {
                auto a = item.area;
                return Box{view.x + a.x, view.y + a.y, a.width, a.height};
            };
            if (auto* root = page.find(root_)) isolation_.focus(ui, area(*root), drag_.dragging());
            auto mouse = isolation_.pointer(ui);
            Page::Pointer pointer{int(mouse.x) - view.x, int(mouse.y) - view.y,
                                  mouse.pressed && view.contains(mouse.x, mouse.y), mouse.down, mouse.released};
            if (!mouse.inside) pointer.x = pointer.y = -1;
            auto box = [&](auto& item) { return isolation_.screen(area(item)); };
            auto begin = [&](auto* item, bool corners) {
                return item && !item->canvas && model_.kind(0) != "Column" && model_.valid(index(item->id)) &&
                       drag_.begin(ui, box(*item), index(item->id), scale() * isolation_.scale(), corners,
                                   root_ != 0);
            };
            if (testing_) {
                if (projected) {
                    if (root_) isolation_.draw(frame, start, panel_.get(), view);
                    return {};
                }
                if (auto status = page.test(view, pointer, dt, root_); !status) return status;
                if (auto* clicked = page.find(page.clicked())) {
                    selected_ = clicked->id;
                    event_ = "Clicked  " + (clicked->text.empty() ? clicked->components : clicked->text);
                }
            } else if (!begin(page.find(selected_), true) && pointer.pressed) {
                if (auto* hit = page.hit(pointer.x, pointer.y, root_)) {
                    selected_ = hit->id;
                    if (panel_) panel_->remember(selected_, view);
                    offset_ = 0;
                    begin(hit, false);
                    if (ui.gestures.twice) {
                        root_ = selected_;
                        drag_.cancel();
                        return {};
                    }
                } else
                    selected_ = root_;
            }
            if (!projected && root_ && !testing_ && previousInteraction != isolation_.interaction()) {
                if (auto* target = page.find(root_)) {
                    auto a = target->visible;
                    int state = isolation_.interaction();
                    Page::Pointer pose{state ? a.x + a.width / 2 : -1, state ? a.y + a.height / 2 : -1,
                                       state == 2, state == 2, false};
                    if (auto status = page.test(view, pose, 0, root_); !status) return status;
                }
            }
            if (!projected)
                if (auto status = page.draw(frame, view, available, root_); !status) return status;
            if (root_) {
                isolation_.draw(frame, start, projected ? panel_.get() : nullptr, view);
                if (inactive || frame.frame().count == start)
                    ui.text({view.x + 5, view.y + 3, view.w - 10, 20},
                            inactive ? "Inactive in this state / Layout" : "No content in this state",
                            0xffc580);
            }
            if (auto* item = page.find(selected_); item && !testing_ && !item->visible.empty()) {
                auto clip = isolation_.viewport();
                if (!item->canvas && model_.kind(0) != "Column" && model_.valid(index(item->id)))
                    drag_.update(
                        ui, box(*item), model_, [&](auto result) { pending = std::move(result); },
                        root_ ? &clip : nullptr);
                else if (!root_) {
                    auto [l, t, w, h] = item->visible;
                    ui.outline({view.x + l, view.y + t, w, h}, 0x56ddff);
                }
            }
            return {};
        };
        auto status = panel_ ? render(*panel_) : render(*canvas_);
        if (pending) commit(std::move(*pending));
        return status;
    }
};
}
