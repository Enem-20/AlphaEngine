#pragma once

#include "Surface.hpp"
#include "TextInput.hpp"
#include "terminal/TerminalScreen.hpp"

namespace Editor {
class TerminalPanel {
    TerminalScreen screen_;
    std::string message_, diagnostic_;
    bool focused_{}, visible_{}, wantedFocus_{}, startPending_{};
    int anchor_{-1}, selection_{-1};
    bool selecting_{};

    void focus(bool active);
    Alpha::Engine::Status copySelection(Alpha::Engine::Window* window) const;

public:
    bool focused() const { return focused_; }
    void activate() { wantedFocus_ = true; }
    void begin(bool blur);
    void finish();
    void events(const std::vector<TextInput::Input>& events, Alpha::Engine::Window* window);
    void draw(Surface& ui, Box box, const std::filesystem::path& directory);
};
}
