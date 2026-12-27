#pragma once

#include "ComponentInspector.hpp"
#include "InspectorNumberDrag.hpp"
#include "PanelLayout.hpp"

namespace Editor {
class InspectorController {
    Surface& ui_;
    PlaySession& play_;
    ComponentInspector& components_;
    const PanelLayout& panels_;
    Status issue_;
    int scroll_{};
    std::string originalKey, originalDraft;
    std::optional<InspectorField> focused;
    static constexpr unsigned border = Palette::border, dim = Palette::muted, focusBorder = Palette::focus;

public:
    InspectorController(Surface& ui, PlaySession& play, ComponentInspector& components,
                        const PanelLayout& panels)
        : ui_(ui), play_(play), components_(components), panels_(panels) {}

    std::string activeKey, draft;
    bool canvasSelected{};
    InspectorNumberDrag numberDrag;
    bool numberHover{};
    void resetScroll() { scroll_ = 0; }
    void body(int x, int w, int bottom, auto draw) {
        constexpr int top = 150;
        const int available = ui_.height - 26;
        Box area{x - 7, top, w + 14, available - top};
        scroll_ = std::clamp(scroll_ + ui_.scroll(area) * 30, 0, std::max(0, bottom - available));
        if (bottom <= available) draw();
        else ui_.region(area, area.x, top + scroll_, ui_.width, ui_.height, draw);
    }

    void commit(Document& doc, auto apply, auto external) {
        if (activeKey.empty()) return;
        auto key = std::exchange(activeKey, {});
        auto field = std::exchange(focused, {});
        canvasSelected = false;
        if (key == std::exchange(originalKey, {}) && draft == originalDraft) return;
        if (key == "Canvas W" || key == "Canvas H") {
            const auto& scene = doc.edit.scene();
            const auto size = key == "Canvas W" ? scene.canvasWidth : scene.canvasHeight;
            if (draft.empty() || draft == std::to_string(size)) return;
        }
        if (field && field->label() == key) apply(*field, draft);
        else external(key, draft);
    }

    Box fieldBox(int y, std::string_view title) {
        int offset = title.contains('.') ? std::clamp(int(title.size()) * 8 + 20, 85,
                                                      std::max(85, ui_.width - panels_.right - 88))
                                         : 85;
        ui_.text({panels_.right + 12, y, offset - 15, 24}, title, dim);
        return {panels_.right + offset, y, ui_.width - panels_.right - offset - 13, 24};
    }
    void field(int y, std::string title, std::string value, std::string key = {}) {
        editBox(fieldBox(y, title), value, key.empty() ? title : key);
    }
    void textField(int y, InspectorField field, const std::string& value) {
        const auto input = fieldBox(y, field.label());
        drawField(input, value, field.label());
        if (!play_.playing() && ui_.click(input)) focusField(field, value);
    }
    void focusField(const InspectorField& field, const std::string& value) {
        focusField(field.label(), value);
        focused = field;
    }
    void focusField(const std::string& key, const std::string& value) {
        focused.reset();
        activeKey = key;
        canvasSelected = key == "Canvas W" || key == "Canvas H";
        draft = value;
        originalKey = key;
        originalDraft = value;
    }
    void drawField(Box input, const std::string& value, const std::string& key, bool hovered = false) {
        bool selected = canvasSelected && key == activeKey && (key == "Canvas W" || key == "Canvas H");
        ui_.fill(input, selected ? Palette::accent : hovered ? Palette::background : Palette::field);
        ui_.outline(input, key == activeKey || numberDrag.editing(key) ? focusBorder : border);
        ui_.text({input.x + 6, input.y, input.w - 10, 24}, key == activeKey ? draft + "|" : value);
    }
    void editBox(Box input, const std::string& value, const std::string& key) {
        drawField(input, value, key);
        if (!play_.playing() && ui_.click(input)) focusField(key, value);
    }
    void numberBox(Document& doc, Box input, double value, InspectorField field, InspectorNumber number) {
        const auto& key = field.label();
        const bool hover = !play_.playing() && !components_.choicesOpen() && !numberDrag.active() && ui_.hover(input);
        const auto label = InspectorNumber::text(value);
        numberHover |= hover && activeKey != key;
        drawField(input, label, key, hover);
        if (!hover || !ui_.click(input)) return;
        if (!ui_.mouse.down) {
            focusField(field, label);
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

    void transform(Document& doc, int x, int w, const Object& objectData, GameObject* object, bool edit) {
        auto& e = doc.edit;
        if (objectData.spatial()) {
            auto& scene = e.scene();
            ui_.text({x, 430, 69, 24}, "1 unit =", dim);
            numberBox(doc, {x + 73, 430, w - 141, 24}, scene.unitScale, InspectorField::unitSize(), {.01, .0001, 10000});
            if (ui_.button({x + w - 65, 430, 65, 24}, scene.unitAlias.empty() ? "Units" : scene.unitAlias,
                           false, edit)) {
                doc.store("Change unit label");
                scene.unitAlias = scene.unitAlias.empty() ? "m" : scene.unitAlias == "m" ? "ft" : "";
            }
            const int step = (w - 72) / 3;
            for (int i = 0; i < 3; ++i)
                ui_.text({x + 73 + i * step, 457, step - 3, 18}, i == 0 ? "X" : i == 1 ? "Y" : "Z",
                         i == 0 ? Palette::axisX : i == 1 ? Palette::axisY : Palette::axisZ, true);
            auto row = [&](int y, const std::string& title, InspectorField kx, InspectorField ky, InspectorField kz,
                           double vx, double vy, double vz, InspectorNumber number) {
                ui_.text({x, y, 71, 24}, title, dim);
                numberBox(doc, {x + 73, y, step - 3, 24}, vx, std::move(kx), number);
                numberBox(doc, {x + 73 + step, y, step - 3, 24}, vy, std::move(ky), number);
                numberBox(doc, {x + 73 + step * 2, y, step - 3, 24}, vz, std::move(kz), number);
            };
            const auto suffix = scene.unitAlias.empty() ? "" : " " + scene.unitAlias;
            row(477, "Pos" + suffix, InspectorField::positionX(), InspectorField::positionY(), InspectorField::positionZ(),
                scene.display(objectData.x), scene.display(objectData.y), scene.display(objectData.z),
                {scene.display(1), scene.display(-100000), scene.display(100000)});
            row(507, "Rotation", InspectorField::rotationX(), InspectorField::rotationY(), InspectorField::rotationZ(),
                objectData.rx, objectData.ry, objectData.rz, InspectorNumber::integer(-360, 360));
            if (objectData.role == "Camera") {
                auto* lens = object ? object->getComponent<Camera3D>() : nullptr;
                numericField(doc, 537, InspectorField::fov(), lens ? lens->verticalFov : objectData.width, InspectorNumber::integer(1, 179));
                numericField(doc, 567, InspectorField::priority(), lens ? lens->priority : objectData.cameraPriority(), InspectorNumber::integer());
            } else {
                row(537, "Size" + suffix, InspectorField::width(), InspectorField::height(), InspectorField::depth(),
                    scene.display(objectData.width), scene.display(objectData.height), scene.display(objectData.depth),
                    {scene.display(1), scene.display(1), scene.display(10000)});
                row(567, "Scale", InspectorField::scaleX(), InspectorField::scaleY(), InspectorField::scaleZ(),
                    objectData.scaleX, objectData.scaleY, objectData.scaleZ, {.01, .0001, 10000});
            }
        } else {
            numericField(doc, 430, InspectorField::positionX(), objectData.x, InspectorNumber::integer(0, e.scene().canvasWidth));
            numericField(doc, 460, InspectorField::positionY(), objectData.y, InspectorNumber::integer(0, e.scene().canvasHeight));
            numericField(doc, 490, InspectorField::width(), objectData.width, InspectorNumber::integer(1, e.scene().canvasWidth));
            numericField(doc, 520, InspectorField::height(), objectData.height, InspectorNumber::integer(1, e.scene().canvasHeight));
            numericField(doc, 550, InspectorField::rotationZ(), objectData.rz, InspectorNumber::integer(-360, 360));
            const int half = (w - 73) / 2;
            ui_.text({x, 580, 71, 24}, "Scale XY", dim);
            numberBox(doc, {x + 73, 580, half - 2, 24}, objectData.scaleX, InspectorField::scaleX(), {.01, .0001, 10000});
            numberBox(doc, {x + 73 + half, 580, half, 24}, objectData.scaleY, InspectorField::scaleY(), {.01, .0001, 10000});
        }
    }

private:
    std::optional<InspectorField::Value> commonValue(Document& doc, const InspectorField& field) {
        auto& selection = doc.edit;
        const int active = selection.index;
        std::optional<InspectorField::Value> common;
        for (int index : selection.selection()) {
            selection.index = index;
            auto value = field.read(selection);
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
        drawField(input, text ? *text : "<mixed>", field.label());
        if (!play_.playing() && ui_.click(input))
            focusField(field, text ? *text : "");
    }
    void groupNumberField(Document& doc, int y, InspectorField field, InspectorNumber number, bool sceneUnits = false) {
        auto value = commonValue(doc, field);
        const auto input = fieldBox(y, field.label());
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
        drawField(input, "<mixed>", field.label());
        if (!play_.playing() && ui_.click(input))
            focusField(field, "");
    }

public:
    Status group(Document& doc, int x, int w, bool edit, bool protectedSelection, auto duplicate, auto eraseObject) {
        auto& selection = doc.edit;
        auto& scene = selection.scene();
        const auto indices = selection.selection();
        ui_.text({x, 158, w, 24}, std::to_string(indices.size()) + " objects selected", Palette::heading);
        groupTextField(doc, 188, InspectorField::name());
        bool allCameras = std::ranges::all_of(indices, [&](int i) { return scene.objects[i].role == "Camera"; });
        bool anyCamera = std::ranges::any_of(indices, [&](int i) { return scene.objects[i].role == "Camera"; });
        int y = 218;
        if (scene.spatial()) {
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
            } else if (!anyCamera) {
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
            groupNumberField(doc, y, InspectorField::positionX(), InspectorNumber::integer(0, scene.canvasWidth));
            y += 30;
            groupNumberField(doc, y, InspectorField::positionY(), InspectorNumber::integer(0, scene.canvasHeight));
            y += 30;
            groupNumberField(doc, y, InspectorField::width(), InspectorNumber::integer(1, scene.canvasWidth));
            y += 30;
            groupNumberField(doc, y, InspectorField::height(), InspectorNumber::integer(1, scene.canvasHeight));
            y += 30;
            groupNumberField(doc, y, InspectorField::rotationZ(), InspectorNumber::integer(-360, 360));
            y += 30;
            groupTextField(doc, y, InspectorField::color());
            y += 30;
        }
        y += 12;
        const int half = w / 2;
        if (ui_.button({x, y, half - 2, 25}, "Duplicate", false, edit && !protectedSelection)) {
            duplicate();
            return std::exchange(issue_, Status{});
        }
        const int cameras = int(std::ranges::count(scene.objects, std::string_view("Camera"), &Object::role));
        const int selectedCameras = int(std::ranges::count_if(indices, [&](int i) {
            return scene.objects[i].role == "Camera";
        }));
        const bool canDelete = edit && !protectedSelection && (!selectedCameras || cameras > selectedCameras);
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
