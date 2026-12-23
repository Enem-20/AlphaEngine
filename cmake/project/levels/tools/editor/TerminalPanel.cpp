#include "TerminalPanel.hpp"

namespace Editor {
namespace {
constexpr int cellWidth = 9, cellHeight = 18, fontSize = 15;
constexpr unsigned background = 0x1b1b1b, foreground = 0xebebeb;

VTermKey terminalKey(SDL_Scancode code) {
    switch (code) {
    case SDL_SCANCODE_RETURN: case SDL_SCANCODE_KP_ENTER: return VTERM_KEY_ENTER;
    case SDL_SCANCODE_TAB: return VTERM_KEY_TAB;
    case SDL_SCANCODE_BACKSPACE: return VTERM_KEY_BACKSPACE;
    case SDL_SCANCODE_ESCAPE: return VTERM_KEY_ESCAPE;
    case SDL_SCANCODE_UP: return VTERM_KEY_UP;
    case SDL_SCANCODE_DOWN: return VTERM_KEY_DOWN;
    case SDL_SCANCODE_LEFT: return VTERM_KEY_LEFT;
    case SDL_SCANCODE_RIGHT: return VTERM_KEY_RIGHT;
    case SDL_SCANCODE_INSERT: return VTERM_KEY_INS;
    case SDL_SCANCODE_DELETE: return VTERM_KEY_DEL;
    case SDL_SCANCODE_HOME: return VTERM_KEY_HOME;
    case SDL_SCANCODE_END: return VTERM_KEY_END;
    case SDL_SCANCODE_PAGEUP: return VTERM_KEY_PAGEUP;
    case SDL_SCANCODE_PAGEDOWN: return VTERM_KEY_PAGEDOWN;
    default:
        if (code >= SDL_SCANCODE_F1 && code <= SDL_SCANCODE_F12)
            return VTermKey(VTERM_KEY_FUNCTION(code - SDL_SCANCODE_F1 + 1));
        return VTERM_KEY_NONE;
    }
}

struct ColorPair {
    unsigned fg = foreground, bg = background;
    bool operator==(const ColorPair&) const = default;
};

void appendCell(std::string& text, const VTermScreenCell& cell) {
    if (!cell.chars[0]) text += ' ';
    else if (cell.chars[0] != 0xffffffffu) {
        for (auto value : cell.chars) {
            if (!value) break;
            char bytes[8];
            text.append(bytes, SDL_UCS4ToUTF8(value, bytes));
        }
    }
}
}

void TerminalPanel::focus(bool active) {
    if (active == focused_) return;
    focused_ = active;
    screen_.focus(active);
}

void TerminalPanel::begin(bool blur) {
    visible_ = false;
    if (blur) focus(false);
    screen_.poll();
}

void TerminalPanel::finish() {
    if (!visible_) {
        focus(false);
        selecting_ = false;
    }
}

void TerminalPanel::copySelection() const {
    if (anchor_ < 0 || anchor_ == selection_ || !screen_.columns()) return;
    const int width = screen_.columns();
    const auto first = std::min(anchor_, selection_), last = std::max(anchor_, selection_);
    std::string text;
    for (int row = first / width; row <= last / width; ++row) {
        std::string line;
        const int from = row == first / width ? first % width : 0;
        const int to = row == last / width ? last % width : width - 1;
        for (int column = from; column <= to; ++column) {
            VTermScreenCell cell{};
            if (screen_.cell(row, column, cell)) appendCell(line, cell);
            else line += ' ';
        }
        const auto end = line.find_last_not_of(' ');
        line.resize(end == std::string::npos ? 0 : end + 1);
        if (row != first / width) text += '\n';
        text += line;
    }
    SDL_SetClipboardText(text.c_str());
}

void TerminalPanel::events(const std::vector<TextInput::Input>& events) {
    if (!focused_) return;
    for (const auto& input : events) {
        if (!input.text.empty()) {
            anchor_ = selection_ = -1;
            const char* text = input.text.data();
            std::size_t size = input.text.size();
            while (size) screen_.character(SDL_StepUTF8(&text, &size), VTERM_MOD_NONE);
            continue;
        }
        const auto& key = input.key;
        const auto mod = key.mod;
        const bool shift = (mod & SDL_KMOD_SHIFT) != 0;
        const bool ctrl = (mod & SDL_KMOD_CTRL) != 0;
        const bool alt = (mod & SDL_KMOD_ALT) != 0 && (mod & SDL_KMOD_MODE) == 0;
        const bool command = (mod & SDL_KMOD_GUI) != 0;
        if (((ctrl && shift) || command) && key.scancode == SDL_SCANCODE_C) {
            copySelection();
            continue;
        }
        if (!screen_.running()) continue;
        if ((ctrl && shift && key.scancode == SDL_SCANCODE_V) ||
            ((mod & SDL_KMOD_GUI) && key.scancode == SDL_SCANCODE_V) ||
            (shift && key.scancode == SDL_SCANCODE_INSERT)) {
            if (auto* text = SDL_GetClipboardText()) {
                screen_.paste(text);
                SDL_free(text);
            }
        } else if (shift && (key.scancode == SDL_SCANCODE_PAGEUP || key.scancode == SDL_SCANCODE_PAGEDOWN)) {
            screen_.scroll(key.scancode == SDL_SCANCODE_PAGEUP ? screen_.rows() : -screen_.rows());
        } else {
            const auto modifiers = VTermModifier((ctrl ? VTERM_MOD_CTRL : 0) |
                                                 (alt ? VTERM_MOD_ALT : 0) | (shift ? VTERM_MOD_SHIFT : 0));
            if (const auto code = terminalKey(key.scancode); code != VTERM_KEY_NONE)
                screen_.key(code, modifiers);
            else if ((ctrl || alt) && (mod & SDL_KMOD_MODE) == 0 && key.key >= 32 && key.key <= 0x10ffff)
                screen_.character(key.key, modifiers);
        }
    }
}

void TerminalPanel::draw(Surface& ui, Box box, const std::filesystem::path& directory) {
    if (box.w < 120 || box.h < 48) return;
    visible_ = true;
    ui.fill(box, background);
    const Box body{box.x + 4, box.y + 27, box.w - 8, box.h - 30};
    const int rows = std::clamp(body.h / cellHeight, 1, 96);
    const int columns = std::clamp(body.w / cellWidth, 1, 240);
    if (ui.button({box.x + box.w - 118, box.y + 1, 64, 23}, "New", false, !screen_.running()))
        startPending_ = true;
    if (ui.button({box.x + box.w - 51, box.y + 1, 49, 23}, "Stop", false, screen_.running())) {
        screen_.close();
        message_.clear();
        anchor_ = selection_ = -1;
        focus(false);
    }
    if (ui.click(body)) wantedFocus_ = true;
    if (wantedFocus_ && !screen_.rows()) startPending_ = true;
    if (std::exchange(startPending_, false)) {
        auto result = screen_.open(directory, rows, columns);
        anchor_ = selection_ = -1;
        message_ = result ? "" : result.error();
        wantedFocus_ = bool(result);
        if (result && focused_) screen_.focus(true);
    }
    if (std::exchange(wantedFocus_, false)) focus(screen_.rows() != 0);
    if (rows != screen_.rows() || columns != screen_.columns()) anchor_ = selection_ = -1;
    screen_.resize(rows, columns);
    if (auto lines = ui.scroll(body)) {
        screen_.scroll(-lines);
        anchor_ = selection_ = -1;
    }
    const auto mouseCell = [&] {
        const int column = std::clamp((int(ui.mouse.x) - body.x) / cellWidth, 0, columns - 1);
        const int row = std::clamp((int(ui.mouse.y) - body.y) / cellHeight, 0, rows - 1);
        return row * columns + column;
    };
    if (ui.click(body)) {
        anchor_ = selection_ = mouseCell();
        selecting_ = true;
    }
    if (selecting_ && ui.mouse.down) selection_ = mouseCell();
    else selecting_ = false;
    const auto first = std::min(anchor_, selection_), last = std::max(anchor_, selection_);
    if (!message_.empty()) {
        ui.text({body.x, body.y, body.w, 20}, message_, 0xff9288);
        return;
    }
    if (!screen_.running())
        ui.text({box.x + 4, box.y + 1, std::max(0, box.w - 124), 23}, "Shell closed", 0xaaaaaa);

    VTermPos cursor{};
    const bool showCursor = screen_.cursor(cursor) && focused_;
    for (int row = 0; row < rows; ++row) {
        std::string text;
        ColorPair paint;
        int start = 0;
        auto flush = [&](int end) {
            if (start >= end) return;
            Box run{body.x + start * cellWidth, body.y + row * cellHeight, (end - start) * cellWidth, cellHeight};
            if (paint.bg != background) ui.fill(run, paint.bg);
            if (text.find_first_not_of(' ') != std::string::npos)
                ui.textWithFont(run, text, paint.fg, "ui/AlphaEditorTerminal.fnt", fontSize);
            text.clear();
        };
        for (int column = 0; column < columns;) {
            VTermScreenCell cell{};
            ColorPair colors;
            int width = 1;
            if (screen_.cell(row, column, cell)) {
                colors = {screen_.color(cell.fg), screen_.color(cell.bg)};
                width = std::clamp(int(cell.width), 1, columns - column);
                if (cell.attrs.reverse) std::swap(colors.fg, colors.bg);
            }
            if (showCursor && cursor.row == row && cursor.col == column)
                std::swap(colors.fg, colors.bg);
            const int index = row * columns + column;
            if (first >= 0 && first != last && index >= first && index <= last) colors.bg = 0x325d89;
            if (colors != paint || width > 1) {
                flush(column);
                start = column;
                paint = colors;
            }
            appendCell(text, cell);
            column += width;
            if (width > 1) {
                flush(column);
                start = column;
            }
        }
        flush(columns);
    }
}
}
