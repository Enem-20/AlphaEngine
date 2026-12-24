#pragma once

#include "InspectorEdit.hpp"
#include "Surface.hpp"
#include <limits>

namespace Editor {
struct InspectorNumber {
    double step{.01}, minimum{-std::numeric_limits<double>::max()}, maximum{std::numeric_limits<double>::max()};
    bool integral{};

    static InspectorNumber integer(double min = std::numeric_limits<int>::min(),
                                   double max = std::numeric_limits<int>::max()) {
        return {.25, min, max, true};
    }
    static std::string text(double value) {
        char buffer[48];
        const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value, std::chars_format::general, 15);
        return {buffer, result.ptr};
    }
};

class InspectorNumberDrag {
    std::optional<InspectorEdit> edit_;
    std::string text_;
    InspectorNumber number_;
    Box box_{};
    double start_{};
    float x_{}, lastX_{};
    double offset_{};
    int page_{}, index_{};
    std::vector<int> selection_;
    unsigned revision_{};
    bool moved_{};

    bool same(const Document& doc) const {
        if (doc.edit.page != page_ || doc.edit.index != index_ || doc.history().head() != revision_)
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
        start_ = value;
        number_ = number;
        x_ = mouse.hasEdgePositions ? mouse.pressX : mouse.x;
        lastX_ = x_;
        offset_ = 0;
        page_ = doc.edit.page;
        index_ = doc.edit.index;
        selection_.clear();
        for (int index : doc.edit.selection())
            selection_.push_back(doc.edit.data.scenes[doc.edit.page].objects[index].id);
        revision_ = doc.history().head();
        moved_ = false;
    }
    void cancel(Document& doc) {
        if (edit_ && doc.edit.page == page_ && doc.history().head() == revision_)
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
        offset_ += (x - lastX_) * number_.step * speed;
        lastX_ = x;
        moved_ |= std::abs(x - x_) >= 3;
        if (moved_) {
            constexpr double precision = 1e9;
            auto value = start_ + offset_;
            if (number_.integral) value = std::round(value);
            else if (std::abs(value) < precision) value = std::round(value * precision) / precision;
            value = std::clamp(value, number_.minimum, number_.maximum);
            if (std::abs(offset_) < 1e-12) value = start_;
            if (auto status = edit_->preview(doc, value); !status && mouse.released) {
                cancel(doc);
                return fail(status.error());
            }
        }
        if (!mouse.released) return false;
        if (!moved_ && box_.contains(x, y)) click(edit_->field(), text_);
        auto result = edit_->finish(doc);
        clear();
        return result;
    }
};
}
