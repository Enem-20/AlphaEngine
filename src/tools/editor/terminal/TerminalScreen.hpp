#pragma once

#include "TerminalProcess.hpp"
#include <vterm.h>
#include <deque>
#include <string>
#include <vector>

namespace Editor {
class TerminalScreen {
    TerminalProcess process_;
    VTerm* terminal_{};
    VTermScreen* screen_{};
    std::deque<std::vector<VTermScreenCell>> history_;
    std::string pending_;
    VTermPos cursor_{};
    int rows_{}, columns_{}, scroll_{};
    bool alternate_{}, cursorVisible_{true};

public:
    TerminalScreen() = default;
    TerminalScreen(const TerminalScreen&) = delete;
    TerminalScreen& operator=(const TerminalScreen&) = delete;
    ~TerminalScreen();

    Alpha::Engine::Status open(const std::filesystem::path& directory, int rows, int columns);
    void close();
    void poll();
    void resize(int rows, int columns);
    void key(VTermKey key, VTermModifier modifiers);
    void character(unsigned value, VTermModifier modifiers);
    void paste(std::string_view text);
    void focus(bool active);
    void scroll(int lines);

    bool running() const { return process_.running(); }
    int rows() const { return rows_; }
    int columns() const { return columns_; }
    bool cell(int row, int column, VTermScreenCell& output) const;
    unsigned color(VTermColor value) const;
    bool cursor(VTermPos& position) const;
};
}
