#pragma once

#include <Alpha/Engine/detail/SceneColumns.hpp>

namespace Alpha::Engine::detail {

class SceneTraversal {
    static constexpr unsigned words = ObjectStorage::dynamic ? 0 : (ObjectStorage::capacity + 31) / 32;
    struct Cursor {
        SceneTraversal* owner;
        Cursor* previous;
        unsigned next{}, stop, end;
        GameBuffer<unsigned, words> skipped;

        Cursor(SceneTraversal& traversal, unsigned extent)
            : owner(&traversal), previous(traversal.current_), stop(extent), end(extent) {
            traversal.current_ = this;
        }
        Cursor(const Cursor&) = delete;
        ~Cursor() { if (owner) owner->current_ = previous; }

        bool exclude(unsigned index) {
            if (index < next || index >= end) return true;
            if (stop == end) {
                const auto count = (end + 31) / 32;
                if (!skipped.ensure(count)) return false;
                for (unsigned i = 0; i < count; ++i) skipped[i] = 0;
            }
            skipped[index / 32] |= 1u << (index % 32);
            if (index < stop) stop = index;
            return true;
        }
    };
    Cursor* current_{};

public:
    SceneTraversal() = default;
    SceneTraversal(const SceneTraversal&) = delete;
    ~SceneTraversal() { cancel(); }

    void cancel() noexcept {
        while (current_) {
            current_->owner = nullptr;
            current_->stop = current_->end = 0;
            current_ = current_->previous;
        }
    }

    [[nodiscard]] bool reuse(unsigned index) {
        for (auto* cursor = current_; cursor; cursor = cursor->previous)
            if (!cursor->exclude(index)) return false;
        return true;
    }

    template<class F> void each(unsigned extent, F&& visit) {
        Cursor cursor(*this, extent);
        while (cursor.next < cursor.stop) visit(cursor.next++);
        while (cursor.next < cursor.end) {
            auto i = cursor.next++;
            if (!(cursor.skipped[i / 32] & (1u << (i % 32)))) visit(i);
        }
    }
};

}
