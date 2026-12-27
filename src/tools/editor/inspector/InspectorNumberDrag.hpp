#pragma once

#include "InspectorEdit.hpp"
#include "InspectorNumber.hpp"

namespace Editor {
class InspectorNumberDrag {
    std::optional<InspectorEdit> edit_;
    std::string text_;
    InspectorMotion motion_;
    Box box_{};
    int page_{}, index_{};
    std::vector<int> selection_;
    std::uint64_t revision_{};

    bool same(const Document& doc) const {
        if (doc.edit.page != page_ || doc.edit.index != index_ || doc.revision() != revision_)
            return false;
        std::vector<int> current;
        for (int index : doc.edit.selection())
            current.push_back(doc.edit.data.scenes[doc.edit.page].objects[index].id);
        return current == selection_;
    }
    void clear() {
        edit_.reset();
    }

  public:
    bool active() const { return edit_.has_value(); }
    bool editing(std::string_view key) const { return edit_ && edit_->field().label() == key; }
    void begin(const Document& doc, const PointerState& mouse, Box box, InspectorField field,
               std::string text, double value, InspectorNumber number) {
        edit_.emplace(std::move(field));
        text_ = std::move(text);
        box_ = box;
        motion_.begin(mouse, value, number);
        page_ = doc.edit.page;
        index_ = doc.edit.index;
        selection_.clear();
        for (int index : doc.edit.selection())
            selection_.push_back(doc.edit.data.scenes[doc.edit.page].objects[index].id);
        revision_ = doc.revision();
    }
    void cancel(Document& doc) {
        if (edit_ && doc.edit.page == page_ && doc.revision() == revision_)
            static_cast<void>(edit_->cancel(doc));
        clear();
    }
    Result<bool> update(Document& doc, const PointerState& mouse, double speed, auto&& click) {
        if (!edit_ || !same(doc) || (!mouse.down && !mouse.released)) {
            cancel(doc);
            return false;
        }
        const float x = mouse.released && mouse.hasEdgePositions ? mouse.releaseX : mouse.x;
        const float y = mouse.released && mouse.hasEdgePositions ? mouse.releaseY : mouse.y;
        auto value = motion_.update(x, speed);
        if (motion_.moved()) {
            if (auto status = edit_->preview(doc, value); !status && mouse.released) {
                cancel(doc);
                return fail(status.error());
            }
        }
        if (!mouse.released) return false;
        if (!motion_.moved() && box_.contains(x, y)) click(edit_->field(), text_);
        auto result = edit_->finish(doc);
        clear();
        return result;
    }
};
}
