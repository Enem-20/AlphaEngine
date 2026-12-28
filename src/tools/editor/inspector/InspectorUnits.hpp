#pragma once

#include "DropdownButton.hpp"
#include "Project.hpp"
#include <array>

namespace Editor {
class InspectorUnits {
    DropdownButton menu_;
    std::array<std::string_view, 4> labels_{"Units", "m", "ft"};
    const Scene* scene_{};
    std::uint64_t revision_{};
    int object_{};
    std::string alias_;

    bool matches(Document& doc) const {
        auto& edit = doc.edit;
        if (doc.revision() != revision_ || unsigned(edit.page) >= edit.data.scenes.size() ||
            &edit.scene() != scene_ || edit.scene().unitAlias != alias_) return false;
        const auto* item = edit.object();
        return item && item->id == object_ && item->spatial() && edit.selectedIds.size() <= 1;
    }

  public:
    void beginFrame() { menu_.beginFrame(); }
    bool active() const { return menu_.active(); }
    void close() { menu_.close(); }

    void button(Surface& ui, Box box, Document& doc, bool edit) {
        const auto visible = ui.visible(box);
        const auto* object = doc.edit.object();
        if (!visible.w || !visible.h || !object || !object->spatial()) return close();
        if (active() && !matches(doc)) close();
        const auto& scene = doc.edit.scene();
        alias_ = scene.unitAlias;
        labels_.back() = alias_;
        const int current = alias_.empty() ? 0 : alias_ == "m" ? 1 : alias_ == "ft" ? 2 : 3;
        menu_.button(ui, box, std::span(labels_).first(current == 3 ? 4 : 3), current, {}, false, edit);
        if (active()) {
            scene_ = &scene;
            revision_ = doc.revision();
            object_ = object->id;
        }
    }

    void draw(Surface& ui, Document& doc, Window* window) {
        if (!active()) return;
        if (!matches(doc)) return close();
        const int selected = menu_.draw(ui, window);
        if (selected < 0) return;
        doc.store("Change unit label");
        doc.edit.scene().unitAlias = selected ? labels_[selected] : std::string_view{};
    }
};
}
