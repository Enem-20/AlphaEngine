#pragma once

#include "CanvasView.hpp"
#include "InspectorEdit.hpp"
#include "ComponentInspector.hpp"
#include "ObjectTree.hpp"
#include "OriginSession.hpp"
#include "SceneEdits.hpp"
#include "ScenePreview.hpp"
#include "SceneView.hpp"
#include "StageField.hpp"

namespace Editor {
class OriginStage {
    OriginSession session_;
    Document& doc_ = session_.document;
    TransformTool tool_;
    CanvasView canvas_;
    SceneView world_;
    ObjectTree tree_;
    ScenePreview preview_;
    bool focus_{true}, snap_{};
    bool adding_{};
    std::string pendingError_;
    std::uint64_t failedDraft_{}, failedProject_{};
    int choiceScroll_{};
    int scroll_{};
    SceneEdits edits_{doc_};

    bool editable(int i) {
        return i >= 0 && i < int(scene().objects.size()) && scene().objects[i].id != session_.cameraId;
    }
    void select(int index) {
        if (!editable(index)) return;
        adding_ = false;
        scroll_ = 0;
        doc_.edit.select({index}, index);
        preview_.clearSelection();
    }

  public:
    StageField field;
    const std::string& name = session_.name;
    bool dragging() const { return tool_.dragging() || canvas_.dragging(); }
    void undo(bool redo) {
        if (dragging()) return;
        if (auto status = session_.undo(redo); !status) field.error = status.error();
        first_ = true;
    }
    bool blocked() const { return !pendingError_.empty(); }
    Status sync(Document& project, bool replace = false) {
        if (dragging()) return {};
        if (!replace && blocked() && failedDraft_ == doc_.revision() && failedProject_ == project.revision())
            return {};
        auto revision = doc_.revision();
        auto status = session_.sync(replace);
        if (!status) {
            pendingError_ = status.error();
            failedDraft_ = doc_.revision();
            failedProject_ = project.revision();
        } else
            pendingError_.clear();
        first_ = first_ || revision != doc_.revision() || doc_.dirty;
        doc_.dirty = false;
        return status;
    }
    void resolve(Surface& ui, Document& project, int x, int w) {
        if (ui.button({x, 103, w, 25}, "Apply my draft", true, session_.pending()))
            (void)sync(project, true);
        else if (ui.button({x, 134, w, 24}, "Discard draft and reload")) {
            if (auto s = session_.discard(); s) {
                pendingError_.clear();
                first_ = true;
                field.cancel();
            } else
                pendingError_ = s.error();
        }
        ui.text({x, 165, w, 23}, pendingError_, 0xff9070);
    }
    explicit OriginStage(Surface& ui) : canvas_(doc_, ui, tool_) {}
    Status open(Document& projectDoc, const std::string& asset) { return session_.open(projectDoc, asset); }
    Scene& scene() { return doc_.edit.scene(); }
    void hierarchy(Surface& ui, int width, int bottom) {
        tree_.draw(
            ui, width, bottom, doc_, true,
            [&](int i, bool, bool, const std::vector<int>&) {
                select(i);
                focus_ = ui.gestures.twice;
            },
            [&](bool child) {
                if (!child) select(0);
                select(edits_.addObject(true));
            },
            [&](const auto& items, int parent) {
                if (!editable(parent) ||
                    !std::ranges::all_of(items, [&](int i) { return i > 0 && editable(i); })) {
                    field.error = "Keep objects under the Origin root";
                    return;
                }
                if (auto result = edits_.reparent(items, parent); !result) field.error = result.error();
            });
    }
    void inspector(Surface& ui, int x, int w, auto&& inspect, ComponentInspector* catalog = nullptr) {
        auto* obj = doc_.edit.object();
        if (!obj) return;
        ui.text({x, 165, w, 23}, field.error.empty() ? obj->role : field.error,
                field.error.empty() ? 0x93c5f5 : 0xff9070);
        int rows = std::max(1, (ui.height - 254) / 26), count = 0;
        scroll_ = std::max(0, scroll_ + ui.scroll({x, 192, w, rows * 26}));
        if (catalog && ui.button({x, ui.height - 58, w / 2, 24}, adding_ ? "Cancel" : "+ Component")) {
            adding_ = !adding_;
            choiceScroll_ = 0;
            if (adding_) catalog->invalidate();
        }
        if (adding_ && catalog) {
            choiceScroll_ = std::max(0, choiceScroll_ + ui.scroll({x, 192, w, rows * 26}));
            for (auto& candidate : catalog->available()) {
                if (ComponentAttachment::check(doc_, *obj, candidate) != ComponentAttachment::Check::Available) continue;
                int row = count++ - choiceScroll_;
                if (row >= 0 && row < rows && ui.button({x, 192 + row * 26, w, 24}, candidate.type)) {
                    if (auto status = ComponentAttachment::apply(doc_, *obj, candidate); !status) {
                        field.error = status.error();
                        return;
                    }
                    adding_ = false;
                    scroll_ = 99999;
                    return;
                }
            }
            choiceScroll_ = std::min(choiceScroll_, std::max(0, count - rows));
            if (!count) ui.text({x, 192, w, 23}, "No available components");
            return;
        }
        auto show = [&](InspectorField prop, StageField::Options options = {}) {
            auto val = prop.read(doc_.edit);
            if (!val) return;
            int row = count++ - scroll_;
            if (row < 0 || row >= rows) return;
            auto text = std::visit(
                [](const auto& v) -> std::string {
                    if constexpr (std::is_arithmetic_v<std::decay_t<decltype(v)>>)
                        return std::to_string(v);
                    else if constexpr (std::is_same_v<std::decay_t<decltype(v)>, std::string>)
                        return v;
                    else
                        return {};
                },
                *val);
            if (obj->spatial() && prop.sceneUnits())
                if (auto number = std::get_if<int>(&*val)) text = std::to_string(scene().display(*number));
            field.draw(
                ui, {x, 192 + row * 26, w, 23}, prop.label(), text,
                [this, prop](std::string input) -> Status {
                    auto result = InspectorEdit::apply(doc_, prop, std::move(input));
                    if (!result) return fail(result.error());
                    return {};
                },
                prop.label() == "Color" ? StageField::Type::Color : StageField::Type::Text, std::move(options));
        };
        using F = InspectorField;
        for (auto prop : {F::name(), F::positionX(), F::positionY(), F::width(), F::height(), F::rotationZ(),
                          F::scaleX(), F::scaleY(), F::color()})
            show(prop);
        if (obj->spatial())
            for (auto prop : {F::positionZ(), F::depth(), F::rotationX(), F::rotationY(), F::scaleZ()})
                show(prop);
        for (const auto& c : obj->components) {
            int row = count++ - scroll_;
            if (row >= 0 && row < rows) {
                Box box{x, 192 + row * 26, w - 65, 24};
                if (ui.button({x + w - 63, box.y, 63, 24}, "Remove")) {
                    doc_.store("Remove " + c.type);
                    obj->components.erase(obj->components.begin() + (&c - obj->components.data()));
                    return;
                }
                if (c.type.starts_with("UI/")) {
                    if (ui.button(box, "View " + c.type)) {
                        inspect(PreviewSource{obj->id, c.type, project.root / "src/ui" / c.type.substr(3),
                                              c.material});
                        return;
                    }
                } else
                    ui.text(box, c.type, 0x93c5f5);
            }
            const auto* description = catalog ? catalog->find(c.type) : nullptr;
            for (auto& f : c.fields) {
                StageField::Options options;
                if (description)
                    for (auto& choice : description->choices)
                        if (choice.field == f.name)
                            options.emplace_back(choice.label, std::to_string(choice.value));
                show(F::component(c.type, f.name), std::move(options));
            }
        }
        scroll_ = std::min(scroll_, std::max(0, count - rows));
        if (ui.button({x + w / 2 + 3, ui.height - 58, w - w / 2 - 3, 24}, "Delete object", false,
                      doc_.edit.index > 0) &&
            edits_.eraseObject())
            select(0);
    }
    Status draw(Runtime& runtime, Surface& ui, Box region, Box view, Navigation nav, PreviewTiles& tiles,
                bool& styled, auto&& spriteFor, auto&& material, const DraftSource auto& drafts, bool refresh,
                bool& close) {
        ui.fill({region.x, region.y, region.w, 31}, 0x303030);
        int x = region.x + 5, y = region.y + 4;
        if (ui.button({x, y, 64, 23}, "Scene")) {
            close = true;
            return {};
        }
        if (ui.button({x + 70, y, 62, 23}, "Focus") || std::exchange(focus_, false)) nav.focus = true;
        if (ui.button({x + 138, y, 46, 23}, "Fit")) nav.reset = true;
        if (region.w > 372) tool_.controls(ui, x + 190, y, scene().spatial(), snap_, region.w > 600);
        if (region.w > 665) ui.text({x + 530, y, region.w - 540, 23}, "Origin / " + name, 0x93c5f5);
        if (refresh || first_) {
            preview_.refresh(scene(), drafts, view, 0, -1);
            first_ = false;
        }
        auto pick = [&](int index, bool) { select(index); };
        auto group = [&](std::vector<int>, int active, int) { select(active); };
        const bool pressed = ui.mouse.pressed;
        if (!nav.moving() && ui.click(view) &&
            preview_.pick(view, int(ui.mouse.x), int(ui.mouse.y),
                          [&](const auto& source) { select(scene().indexOf(source.owner)); }))
            ui.mouse.pressed = false;
        Status status;
        if (scene().spatial()) {
            auto& camera = scene().objects[scene().camera()];
            tool_.update(doc_, ui.mouse, snap_, view, world_.camera().eye(camera));
            status = world_.draw(runtime, ui, {view.x, view.y, unsigned(view.w), unsigned(view.h)}, doc_, tool_,
                                 nav, tiles, pick, group, material);
        } else {
            const float scale =
                std::min(float(view.w) / scene().canvasWidth, float(view.h) / scene().canvasHeight);
            status = canvas_.draw(
                runtime.draw(), nav,
                {view, {region.x, region.y + 31, region.w, region.h - 31}, scale, snap_, true, false, false},
                styled, pick, group, spriteFor, material);
        }
        ui.mouse.pressed = pressed;
        preview_.draw(runtime.draw(), view, [&](const char* path) { return material(path) != nullptr; });
        preview_.outline(ui, view);
        if (!preview_.error.empty())
            ui.text({view.x + 5, view.y + 5, view.w - 10, 23}, preview_.error, 0xff9988);
        return status;
    }

  private:
    bool first_{true};
};
}
