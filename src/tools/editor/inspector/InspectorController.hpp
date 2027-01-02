#pragma once

#include "ComponentInspector.hpp"
#include "InspectorBody.hpp"
#include "InspectorNumberDrag.hpp"
#include "InspectorUnits.hpp"
#include "OriginInspector.hpp"
#include "PlayEditDialog.hpp"
#include "PanelLayout.hpp"
#include "FieldError.hpp"

namespace Editor {
class InspectorController {
    Surface& ui_;
    PlaySession& play_;
    ComponentInspector& components_;
    const PanelLayout& panels_;
    Status issue_;
    InspectorBody body_;
    InspectorUnits units_;
    std::string originalKey, originalDraft;
    std::optional<InspectorField> focused;
    std::string rejected_, reason_;
    Box invalidBox_{};
    std::optional<InspectorNumber> range_;
    static constexpr unsigned border = Palette::border, dim = Palette::muted, focusBorder = Palette::focus;

public:
    InspectorController(Surface& ui, PlaySession& play, ComponentInspector& components,
                        const PanelLayout& panels)
        : ui_(ui), play_(play), components_(components), panels_(panels) {}

    std::string activeKey, draft;
    bool selectedText{};
    InspectorNumberDrag numberDrag;
    OriginInspector overrides;
    PlayEdits playEdits;
    PlayEditDialog playDialog{components_};
    bool numberHover{};
    void beginFrame() { units_.beginFrame(); }
    bool choosingUnit() const { return units_.active(); }
    void drawUnits(Document& doc, Window* window) { units_.draw(ui_, doc, window); }
    void resetScroll() {
        body_.reset();
        overrides.close();
    }
    void body(int x, int w, int bottom, auto draw) {
        body_.draw(ui_, x, w, bottom, draw);
    }

    bool editingField() const { return focused && activeKey == focused->label(); }
    bool invalid() const { return editingField() && !reason_.empty() && rejected_ == draft; }
    const std::string& reason() const { return reason_; }
    void drawError(int labelLeft) {
        if (invalid()) FieldError::draw(ui_, invalidBox_, reason_, labelLeft);
        invalidBox_ = {};
    }
    void cancel() {
        units_.close();
        activeKey.clear();
        focused.reset();
        originalKey.clear();
        range_.reset();
        reason_.clear();
        selectedText = false;
        invalidBox_ = {};
    }
    bool commit(Document& doc, auto apply, auto external) {
        if (activeKey.empty()) return true;
        if (activeKey != originalKey || draft != originalDraft) {
            if (editingField()) {
                if (auto status = apply(*focused, draft); !status) {
                    rejected_ = draft;
                    reason_ = focused->hint(doc.edit.scene());
                    if (reason_.empty()) {
                        reason_ = status.error();
                        if (range_) reason_ += ". " + range_->hint();
                    }
                    return false;
                }
            } else external(activeKey, draft);
        }
        cancel();
        return true;
    }

    Box fieldBox(int y, std::string_view title) {
        const int available = ui_.width - panels_.right;
        const int limit = title.contains('.') ? available - 88 : available / 2;
        const int offset = std::clamp(int(title.size()) * 8 + 20, 85, std::max(85, limit));
        ui_.text({panels_.right + 12, y, offset - 15, 24}, title, dim);
        return {panels_.right + offset, y, ui_.width - panels_.right - offset - 13, 24};
    }
    void field(int y, std::string title, std::string value, std::string key = {}) {
        editBox(fieldBox(y, title), value, key.empty() ? title : key);
    }
    void textField(int y, InspectorField field, const std::string& value) {
        const auto input = fieldBox(y, field.label());
        const bool enabled = !play_.playing() || field.liveEditable();
        drawField(input, value, field.label(), false, enabled);
        if (enabled && ui_.click(input)) focusField(field, value);
    }
    void focusField(const InspectorField& field, const std::string& value) {
        focusField(field.label(), value);
        focused = field;
    }
    void focusField(const std::string& key, const std::string& value) {
        cancel();
        activeKey = key;
        selectedText = key == "Canvas W" || key == "Canvas H";
        draft = value;
        originalKey = key;
        originalDraft = value;
    }
    void drawField(Box input, const std::string& value, const std::string& key, bool hovered = false, bool enabled = true) {
        if (enabled && !components_.choicesOpen()) ui_.cursor(input, CursorShape::Text);
        if (key == activeKey && invalid()) invalidBox_ = ui_.visible(input);
        bool selected = selectedText && key == activeKey;
        ui_.fill(input, selected ? Palette::accent : hovered ? Palette::background : Palette::field);
        ui_.outline(input, key == activeKey || numberDrag.editing(key) ? focusBorder : border);
        ui_.text({input.x + 6, input.y, input.w - 10, 24}, key == activeKey ? draft + "|" : value,
                 enabled ? Palette::text : Palette::disabled);
    }
    void editBox(Box input, const std::string& value, const std::string& key) {
        drawField(input, value, key, false, !play_.playing());
        if (!play_.playing() && ui_.click(input)) focusField(key, value);
    }
    void numberBox(Document& doc, Box input, double value, InspectorField field, InspectorNumber number) {
        const auto& key = field.label();
        const bool enabled = !play_.playing() || (doc.edit.selectedIds.size() <= 1 && field.liveEditable());
        const bool hover = enabled && !components_.choicesOpen() && !numberDrag.active() && ui_.hover(input);
        const auto label = InspectorNumber::text(value, play_.playing() && !number.integral);
        numberHover |= hover && activeKey != key;
        drawField(input, label, key, hover, enabled);
        if (key == activeKey) range_ = number;
        if (!hover || !ui_.click(input)) return;
        if (play_.playing() || !ui_.mouse.down) {
            focusField(field, label);
            range_ = number;
        } else {
            const auto box = ui_.absolute(input);
            auto mouse = ui_.mouse;
            mouse.x += box.x - input.x;
            mouse.y += box.y - input.y;
            mouse.pressX += box.x - input.x;
            mouse.pressY += box.y - input.y;
            activeKey.clear();
            numberDrag.begin(doc, mouse, box, std::move(field), label, value, number);
        }
    }
    void numericField(Document& doc, int y, InspectorField field, double value, InspectorNumber number) {
        const auto box = fieldBox(y, field.label());
        numberBox(doc, box, value, std::move(field), number);
    }

private:
    void transform2D(const TransformGrid<2>& grid, const Scene& scene, const Object& data,
                     bool sized, auto field) {
        grid.axes(ui_);
        grid.label(ui_, 0, "Pos px");
        field(grid.cell(0, 0), data.x, InspectorField::positionX(), InspectorNumber::integer(0, scene.canvasWidth));
        field(grid.cell(0, 1), data.y, InspectorField::positionY(), InspectorNumber::integer(0, scene.canvasHeight));
        grid.label(ui_, 1, "Rotation");
        field(grid.angle(ui_, 1), data.rz, InspectorField::rotationZ(), InspectorNumber::integer(-360, 360));
        if (!sized) return;
        grid.label(ui_, 2, "Size px");
        field(grid.cell(2, 0), data.width, InspectorField::width(), InspectorNumber::integer(1, scene.canvasWidth));
        field(grid.cell(2, 1), data.height, InspectorField::height(), InspectorNumber::integer(1, scene.canvasHeight));
    }

public:
    void transform(Document& doc, int x, int w, ObjectTransformLayout layout, const Object& objectData,
                   GameObject* object, bool edit) {
        auto& scene = doc.edit.scene();
        if (objectData.spatial()) {
            const int units = layout.units();
            ui_.text({x, units, 69, 24}, "1 unit =", dim);
            numberBox(doc, {x + 73, units, w - 141, 24}, scene.unitScale, InspectorField::unitSize(), {.01, .0001, 10000});
            units_.button(ui_, {x + w - 65, units, 65, 24}, doc, edit);
            const TransformGrid<3> grid{x, layout.axes3D(), w};
            grid.axes(ui_);
            auto row = [&](int index, std::string_view title, InspectorField kx, InspectorField ky, InspectorField kz,
                           double vx, double vy, double vz, InspectorNumber number) {
                grid.label(ui_, index, title);
                numberBox(doc, grid.cell(index, 0), vx, std::move(kx), number);
                numberBox(doc, grid.cell(index, 1), vy, std::move(ky), number);
                numberBox(doc, grid.cell(index, 2), vz, std::move(kz), number);
            };
            const auto suffix = scene.unitAlias.empty() ? "" : " " + scene.unitAlias;
            row(0, "Pos" + suffix, InspectorField::positionX(), InspectorField::positionY(), InspectorField::positionZ(),
                scene.display(objectData.x), scene.display(objectData.y), scene.display(objectData.z),
                {scene.display(1), scene.display(-100000), scene.display(100000)});
            row(1, "Rotation", InspectorField::rotationX(), InspectorField::rotationY(), InspectorField::rotationZ(),
                objectData.rx, objectData.ry, objectData.rz, InspectorNumber::integer(-360, 360));
            if (objectData.parts.legacyCamera) {
                auto* lens = object ? object->getComponent<Camera3D>() : nullptr;
                numericField(doc, grid.y(2), InspectorField::fov(), lens ? lens->verticalFov : objectData.cameraFov(),
                             InspectorNumber::integer(1, 179));
                numericField(doc, grid.y(3), InspectorField::priority(), lens ? lens->priority : objectData.cameraPriority(), InspectorNumber::integer());
            } else {
                if (objectData.renderable()) row(2, "Size" + suffix, InspectorField::width(), InspectorField::height(), InspectorField::depth(),
                    scene.display(objectData.width), scene.display(objectData.height), scene.display(objectData.depth),
                    {scene.display(1), scene.display(1), scene.display(10000)});
                row(3, "Scale", InspectorField::scaleX(), InspectorField::scaleY(), InspectorField::scaleZ(),
                    objectData.scaleX, objectData.scaleY, objectData.scaleZ, {.01, .0001, 10000});
            }
        } else {
            transform2D({x, layout.axes2D(), w}, scene, objectData, objectData.renderable(),
                [&](Box box, int value, InspectorField field, InspectorNumber number) {
                    numberBox(doc, box, value, std::move(field), number);
                });
        }
    }

private:
    std::optional<InspectorField::Value> commonValue(Document& doc, const InspectorField& field) {
        auto& selection = doc.edit;
        const int active = selection.index;
        std::optional<InspectorField::Value> common;
        for (int index : selection.selection()) {
            selection.index = index;
            auto value = field.displayed(selection);
            if (!value) {
                selection.index = active;
                issue_ = fail(value.error());
                return {};
            }
            if (common && *common != *value) {
                selection.index = active;
                return {};
            }
            common = std::move(*value);
        }
        selection.index = active;
        return common;
    }
    void groupTextField(Document& doc, int y, InspectorField field) {
        auto value = commonValue(doc, field);
        const auto* text = value ? std::get_if<std::string>(&*value) : nullptr;
        const auto input = fieldBox(y, field.label());
        drawField(input, text ? *text : "<mixed>", field.label(), false, !play_.playing());
        if (!play_.playing() && ui_.click(input))
            focusField(field, text ? *text : "");
    }
    void groupNumberField(Document& doc, int y, InspectorField field, InspectorNumber number, bool sceneUnits = false) {
        const auto input = fieldBox(y, field.label());
        groupNumberBox(doc, input, std::move(field), number, sceneUnits);
    }
    void groupNumberBox(Document& doc, Box input, InspectorField field, InspectorNumber number, bool sceneUnits = false) {
        auto value = commonValue(doc, field);
        if (value) {
            auto numeric = std::visit([](const auto& item) -> std::optional<double> {
                using T = std::decay_t<decltype(item)>;
                if constexpr (std::is_arithmetic_v<T>)
                    return double(item);
                else
                    return {};
            }, *value);
            if (numeric) {
                if (sceneUnits)
                    *numeric = doc.edit.scene().display(int(std::lround(*numeric)));
                numberBox(doc, input, *numeric, std::move(field), number);
                return;
            }
        }
        drawField(input, "<mixed>", field.label(), false, !play_.playing());
        if (!play_.playing() && ui_.click(input)) {
            focusField(field, "");
            range_ = number;
        }
    }

public:
    Status group(Document& doc, int x, int w, bool edit, bool protectedSelection, auto duplicate, auto eraseObject) {
        auto& selection = doc.edit;
        auto& scene = selection.scene();
        const auto indices = selection.selection();
        ui_.text({x, 158, w, 24}, std::to_string(indices.size()) + " objects selected", Palette::heading);
        groupTextField(doc, 188, InspectorField::name());
        const bool allCameras = std::ranges::all_of(indices, [&](int i) { return scene.objects[i].hasCamera(); });
        const bool cameraPreset = std::ranges::any_of(indices, [&](int i) { return !scene.objects[i].renderable(); });
        int y = ObjectTransformLayout::selectionTop;
        const bool spatial = selection.object()->spatial();
        if (std::ranges::any_of(indices, [&](int i) { return scene.objects[i].spatial() != spatial; })) {
            ui_.text({x, y, w, 24}, "Mixed 2D and 3D selection", dim);
            y += 30;
        } else if (spatial) {
            const auto unit = [&](int value) { return scene.display(value); };
            const InspectorNumber position{unit(1), unit(-100000), unit(100000)};
            const InspectorNumber size{unit(1), unit(1), unit(100000)};
            groupNumberField(doc, y, InspectorField::positionX(), position, true);
            y += 30;
            groupNumberField(doc, y, InspectorField::positionY(), position, true);
            y += 30;
            groupNumberField(doc, y, InspectorField::positionZ(), position, true);
            y += 30;
            groupNumberField(doc, y, InspectorField::rotationX(), InspectorNumber::integer(-360, 360));
            y += 30;
            groupNumberField(doc, y, InspectorField::rotationY(), InspectorNumber::integer(-360, 360));
            y += 30;
            groupNumberField(doc, y, InspectorField::rotationZ(), InspectorNumber::integer(-360, 360));
            y += 30;
            if (allCameras) {
                groupNumberField(doc, y, InspectorField::fov(), InspectorNumber::integer(1, 179));
                y += 30;
            }
            if (!cameraPreset) {
                groupNumberField(doc, y, InspectorField::width(), size, true);
                y += 30;
                groupNumberField(doc, y, InspectorField::height(), size, true);
                y += 30;
                groupNumberField(doc, y, InspectorField::depth(), size, true);
                y += 30;
                groupNumberField(doc, y, InspectorField::scaleX(), {.01, .0001, 10000});
                y += 30;
                groupNumberField(doc, y, InspectorField::scaleY(), {.01, .0001, 10000});
                y += 30;
                groupNumberField(doc, y, InspectorField::scaleZ(), {.01, .0001, 10000});
                y += 30;
                groupTextField(doc, y, InspectorField::color());
                y += 30;
            }
        } else {
            const TransformGrid<2> grid{x, y, w};
            transform2D(grid, scene, *selection.object(), true,
                [&](Box box, int, InspectorField field, InspectorNumber number) {
                    groupNumberBox(doc, box, std::move(field), number);
                });
            y = grid.y(3);
            groupTextField(doc, y, InspectorField::color());
            y += 30;
        }
        y += 12;
        const int half = w / 2;
        if (ui_.button({x, y, half - 2, 25}, "Duplicate", false, edit && !protectedSelection)) {
            duplicate();
            return std::exchange(issue_, Status{});
        }
        const bool canDelete = edit && !protectedSelection && scene.canErase(indices);
        if (ui_.button({x + half, y, w - half, 25}, "Delete", false, canDelete)) {
            eraseObject();
            return std::exchange(issue_, Status{});
        }
        if (!edit)
            ui_.text({x, y + 34, w, 24}, "Group editing is unavailable in Play mode", dim);
        return std::exchange(issue_, Status{});
    }
};
}
