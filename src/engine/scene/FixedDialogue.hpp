#pragma once

#include <span>
#include <string_view>

namespace Alpha::Engine {
class FixedDialogue {
  public:
    struct Text {
        const char* value[2];
        const char* operator[](bool second) const { return value[second]; }
    };
    struct Reply {
        Text text;
        unsigned next, alternate;
        const char* action;
    };
    struct Line {
        Text text;
        std::span<const Reply> replies;
    };

  private:
    std::span<const Line> lines_;
    std::span<const unsigned> entries_;
    unsigned current_{}, selected_{};
    bool second_{};

  public:
    constexpr FixedDialogue(std::span<const Line> lines, std::span<const unsigned> entries)
        : lines_(lines), entries_(entries) {}
    auto entries() const { return entries_; }
    bool start(unsigned index) {
        if (index >= lines_.size()) return false;
        current_ = index;
        selected_ = 0;
        return true;
    }
    unsigned id() const { return current_; }
    const Line& lookup(unsigned index) const { return lines_[index]; }
    const Line& line() const { return lookup(current_); }
    const char* text() const { return line().text[second_]; }
    unsigned choices() const { return line().replies.size(); }
    void switchLanguage() { second_ = !second_; }
    bool secondLanguage() const { return second_; }
    void select(unsigned i) {
        if (i < choices()) selected_ = i;
    }
    std::string_view advance(bool alternate = false) {
        if (selected_ >= choices()) return {};
        auto& reply = line().replies[selected_];
        if (*reply.action) return reply.action;
        start(alternate ? reply.alternate : reply.next);
        return {};
    }
};
}
