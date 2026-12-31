#pragma once
#include "SplineHandles.hpp"
#include "InspectorBody.hpp"
#include "StageField.hpp"
#include "SceneController.hpp"

namespace Editor {
class SplineStage {
    using Asset = Authoring::SplineAsset;
    using Settings = Authoring::SplineSettings;
    SplineDraft draft_;
    SplineHandles handles_;
    InspectorBody body_;
    int scroll_{};
    bool editable_{};
    void feedback(Status s) { field.error = s ? "" : s.error(); }
    void input(Surface &ui, Box box, std::string_view name, auto access) {
        using T = std::decay_t<decltype(access(std::declval<Asset &>()))>;
        const auto &value = access(draft_.asset());
        auto type = StageField::Type::Number;
        std::string text;
        if constexpr (std::same_as<T, std::string>) {
            type = StageField::Type::Text;
            text = value;
        } else if constexpr (std::same_as<T, bool>) {
            type = StageField::Type::Flag;
            text = value ? "true" : "false";
        } else {
            char number[40];
            text.assign(number, std::to_chars(number, number + sizeof(number), value).ptr);
        }
        field.draw(
            ui, box, name, text,
            [this, access](std::string entry) -> Status {
                T next{};
                if constexpr (std::same_as<T, std::string>)
                    next = entry;
                else if constexpr (std::same_as<T, bool>)
                    next = entry == "true";
                else {
                    auto end = entry.data() + entry.size();
                    auto read = std::from_chars(entry.data(), end, next);
                    if (read.ec != std::errc{} || read.ptr != end)
                        return fail("Enter a valid number");
                }
                return draft_.edit([&](Asset &a) { access(a) = next; });
            },
            type);
    }

  public:
    StageField field;
    std::filesystem::path path;
    bool dragging() const { return handles_.dragging(); }
    bool cancel() { return handles_.cancel() || field.cancel(); }
    Status change(const std::string &text) {
        handles_.cancel();
        return draft_.load(text);
    }
    Status open(const CodeDocument &doc, auto publish) {
        path = doc.path;
        editable_ = doc.editable();
        return draft_.open(doc.text, std::move(publish));
    }
    void hierarchy(Surface &ui, int w, int bottom) {
        ui.text({8, 42, w - 16, 25}, "Control points", Palette::heading);
        const int rows = std::max(0, (bottom - 70) / 26);
        const int count = int(draft_.asset().points.size());
        scroll_ = std::clamp(scroll_ + ui.scroll({0, 68, w, bottom - 68}) * 2, 0, std::max(0, count - rows));
        for (int i = scroll_; i < std::min(count, scroll_ + rows); ++i)
            if (ui.button({4, 69 + (i - scroll_) * 26, w - 8, 24}, "Point " + std::to_string(i + 1),
                          unsigned(i) == draft_.selected(), !field.active() && !handles_.dragging()))
                draft_.select(i);
    }
    bool inspector(Surface &ui, int x, int w, bool dirty, bool editable) {
        editable_ = editable;
        ui.text({x, 44, w, 24}, dirty ? "3D Spline *" : "3D Spline", Palette::heading);
        ui.text({x, 70, w, 24}, path.filename().string());
        if (ui.button({x, 98, w, 24}, "Open source"))
            return true;
        if (!editable) {
            ui.text({x, 125, w, 24}, "Read only", Palette::muted);
            return false;
        }
        ui.text({x, 125, w, 23}, field.error.empty() ? draft_.warning() : field.error, Palette::error);
        body_.draw(ui, x, w, 764, [&] {
            const auto &a = draft_.asset();
            auto point = draft_.selected();
            auto group = ui.group({x - 7, 150, w + 14, 173}, "Point " + std::to_string(point + 1));
            int y = group.y;
            auto row = [&] {
                Box b{x, y, w, 24};
                y += 27;
                return b;
            };
            input(ui, row(), "X", [point](auto &b) -> auto & { return b.points[point].x; });
            input(ui, row(), "Y", [point](auto &b) -> auto & { return b.points[point].y; });
            input(ui, row(), "Z", [point](auto &b) -> auto & { return b.points[point].z; });
            bool ready = !field.active() && !handles_.dragging();
            if (ui.button({x, y, w / 3 - 2, 23}, "Earlier", false, ready && point))
                feedback(draft_.reorder(-1));
            if (ui.button({x + w / 3, y, w / 3 - 2, 23}, "Later", false, ready && point + 1 < a.points.size()))
                feedback(draft_.reorder(1));
            if (ui.button({x + 2 * w / 3, y, w / 3, 23}, "Remove", false,
                          ready && a.points.size() > (a.closed ? 3u : 2u)))
                feedback(draft_.remove());
            if (ui.button({x, y + 27, w, 23}, "Insert midpoint", false, ready && a.points.size() < Asset::maxPoints))
                feedback(draft_.insert());
            y = ui.group({x - 7, 331, w + 14, 416}, "Path and geometry").y;
            input(ui, row(), "Scene", [](auto &b) -> auto & { return b.scene; });
            input(ui, row(), "Path ID", [](auto &b) -> auto & { return b.id; });
            input(ui, row(), "Smooth", [](auto &b) -> auto & { return b.smooth; });
            input(ui, row(), "Loop", [](auto &b) -> auto & { return b.closed; });
            field.selector(ui, row(), "Kind", Settings::kinds, int(a.settings.kind), [this](int i) {
                feedback(draft_.edit([&](Asset &b) { b.settings.kind = Settings::Kind(i); }));
            });
            input(ui, row(), "Model", [](auto &b) -> auto & { return b.settings.model; });
            input(ui, row(), "Material", [](auto &b) -> auto & { return b.settings.material; });
            input(ui, row(), "Width", [](auto &b) -> auto & { return b.settings.width; });
            input(ui, row(), "Height", [](auto &b) -> auto & { return b.settings.height; });
            input(ui, row(), "Spacing", [](auto &b) -> auto & { return b.settings.spacing; });
            input(ui, row(), "Thickness", [](auto &b) -> auto & { return b.settings.thickness; });
            input(ui, row(), "Collision", [](auto &b) -> auto & { return b.settings.collision; });
            field.draw(
                ui, row(), "Color", Authoring::SplineBake::rgb(a.settings.color),
                [this](std::string text) -> Status {
                    if (text.size() != 7 || text.front() != '#')
                        return fail("Use #RRGGBB");
                    unsigned rgb{};
                    const auto end = text.data() + text.size();
                    auto result = std::from_chars(text.data() + 1, end, rgb, 16);
                    if (result.ec != std::errc{} || result.ptr != end)
                        return fail("Use #RRGGBB");
                    return draft_.edit([&](Asset &b) { b.settings.color = rgb; });
                },
                StageField::Type::Color);
            ui.text(row(), draft_.summary(), Palette::muted);
        });
        return false;
    }
    Status draw(auto &frame, auto &context) {
        auto &ui = frame.ui;
        auto region = frame.region;
        auto &controller = context.controller;
        frame.styled = true;
        frame.close = ui.button({region.x + 5, region.y + 4, 66, 23}, "Scene");
        if (ui.button({region.x + 75, region.y + 4, 62, 23}, "Snap", controller.snap))
            controller.snap = !controller.snap;
        ui.text({region.x + 145, region.y + 4, region.w - 150, 23},
                "Click to add    Drag to move    Shift + drag for height    Esc to cancel", Palette::muted);
        auto &scene = context.document.edit.scene();
        if (scene.name != draft_.asset().scene || !scene.spatial()) {
            ui.text(frame.view, "Open the 3D scene " + draft_.asset().scene + " to edit this path", Palette::warning,
                    true);
            return {};
        }
        auto box = frame.view;
        Levels::View view{box.x, box.y, unsigned(box.w), unsigned(box.h)};
        auto ignore = [](auto &&...) {};
        auto &world = controller.world;
        if (auto s =
                world.draw(frame.runtime, ui, view, context.document, controller.transform, controller.navigation,
                           context.tiles, ignore, ignore, context.material, true, ignore, true);
            !s)
            return s;
        const auto &camera = scene.objects[scene.camera()];
        auto result = handles_.draw(frame.runtime.draw(), ui, box, world.camera().eye(camera), camera, draft_,
                                    editable_ && !field.active() && !controller.navigation.moving(),
                                    controller.snap ? controller.transform.snapMove3D() : .01f);
        if (!result)
            feedback(std::move(result));
        return {};
    }
};
} // namespace Editor
