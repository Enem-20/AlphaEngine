#pragma once
#include "CodeDocument.hpp"

namespace Editor {
// Positions survive document eviction. Keep no references to drafts or their undo trees.
class CodeNavigation {
    struct Position {
        int line, column;
        static Position capture(const CodeDocument& doc, std::size_t at) {
            return {doc.row(at), doc.column(at)};
        }
        std::size_t offset(const CodeDocument& doc) const {
            return doc.atColumn(doc.lineStart(line), column);
        }
        bool operator==(const Position&) const = default;
    };

  public:
    struct Place {
        std::filesystem::path path;
        Position cursor, anchor;
        int first, left;
        bool wrap, reveal;
        void restore(CodeDocument& doc, auto& viewport) const {
            doc.move(anchor.offset(doc));
            doc.move(cursor.offset(doc), true);
            viewport.first = first;
            viewport.left = left;
            viewport.reveal = reveal || wrap != viewport.wrap;
            viewport.drag = false;
        }
    };
    static Place capture(const CodeDocument& doc, const auto& viewport) {
        const auto cursor = Position::capture(doc, doc.cursor);
        return {doc.path, cursor, doc.anchor == doc.cursor ? cursor : Position::capture(doc, doc.anchor),
                viewport.first, viewport.left, viewport.wrap, viewport.reveal};
    }

  private:
    using Stack = std::vector<Place>;
    Stack back_, forward_;
    static void push(Stack& stack, Place place) {
        if (place.path.empty()) return;
        if (!stack.empty() && stack.back().path == place.path && stack.back().cursor == place.cursor)
            stack.pop_back();
        if (stack.size() == 64) stack.erase(stack.begin());
        stack.push_back(std::move(place));
    }

  public:
    void record(Place previous, const CodeDocument& current) {
        if (previous.path.empty() ||
            (previous.path == current.path && previous.cursor == Position::capture(current, current.cursor))) return;
        push(back_, std::move(previous));
        forward_.clear();
    }
    bool available(bool forward) const { return !(forward ? forward_ : back_).empty(); }
    void travel(bool forward, Place current, auto&& visit) {
        auto& source = forward ? forward_ : back_;
        while (!source.empty()) {
            auto place = std::move(source.back());
            source.pop_back();
            if (!visit(place)) continue; // A file may have disappeared outside the editor.
            push(forward ? back_ : forward_, std::move(current));
            return;
        }
    }
    void relocate(auto&& destination) {
        for (auto* stack : {&back_, &forward_}) {
            for (auto& place : *stack) place.path = destination(place.path);
            std::erase_if(*stack, [](const Place& place) { return place.path.empty(); });
        }
    }
};
}
