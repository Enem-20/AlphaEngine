#pragma once

#include "DropdownButton.hpp"
#include "Output.hpp"
#include <array>

namespace Editor {
class ConsoleFilters {
    static constexpr Output::Source sources[]{Output::Editor, Output::Game, Output::Console, Output::Build};
    static constexpr auto labels = [] {
        std::array<std::string_view, std::size(sources) + 1> names{"All sources"};
        for (unsigned i = 0; i < std::size(sources); ++i)
            names[i + 1] = Output::names[sources[i]];
        return names;
    }();
    static constexpr std::string_view levels[]{"All levels", "Warnings +", "Errors"};
    DropdownButton sources_, levels_;
    bool output_;
    int source_{}, severity_{};

  public:
    explicit ConsoleFilters(bool output) : output_(output) {}
    bool accepts(const Output::Line& line) const {
        return (output_ || line.source != Output::Build) && (!source_ || line.source == sources[source_ - 1]) &&
               line.level >= severity_;
    }
    bool active() const { return sources_.active() || levels_.active(); }
    void beginFrame() {
        sources_.beginFrame();
        levels_.beginFrame();
    }
    void buttons(Surface& ui, Box b) {
        const int available = b.w - (output_ ? 67 : 6);
        const int width = std::min(90, available >= 148 ? available / 2 : available);
        const auto names = std::span(labels).first(labels.size() - int(!output_));
        sources_.button(ui, {b.x + 2, b.y + 1, width, 24}, names, source_, source_ ? "" : "Sources");
        if (available >= 148)
            levels_.button(ui, {b.x + 4 + width, b.y + 1, width, 24}, levels, severity_,
                           !severity_ ? "Levels" : severity_ == Output::Warning ? "Warn +" : "");
    }
    bool draw(Surface& ui, Window* window) {
        if (int selected = sources_.draw(ui, window); selected >= 0)
            source_ = selected;
        else if (int selected = levels_.draw(ui, window); selected >= 0)
            severity_ = selected;
        else
            return false;
        return true;
    }
};
}
