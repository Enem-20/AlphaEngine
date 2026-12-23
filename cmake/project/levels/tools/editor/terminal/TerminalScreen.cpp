#include "TerminalScreen.hpp"

#include <algorithm>
#include <array>

namespace Editor {
using Alpha::Engine::Status;
using Alpha::Engine::fail;

TerminalScreen::~TerminalScreen() { close(); }

Status TerminalScreen::open(const std::filesystem::path& directory, int rows, int columns) {
    close();
    if (auto result = process_.open(directory, rows, columns); !result) return result;
    terminal_ = vterm_new(rows, columns);
    if (!terminal_) {
        close();
        return fail("Cannot allocate terminal screen");
    }
    rows_ = rows;
    columns_ = columns;
    vterm_set_utf8(terminal_, 1);
    vterm_output_set_callback(terminal_, [](const char* bytes, std::size_t size, void* context) {
        auto& pending = static_cast<TerminalScreen*>(context)->pending_;
        constexpr std::size_t capacity = 128 * 1024;
        pending.append(bytes, std::min(size, capacity - pending.size()));
    }, this);
    screen_ = vterm_obtain_screen(terminal_);
    static const VTermScreenCallbacks callbacks{
        .movecursor = [](VTermPos position, VTermPos, int visible, void* user) {
            auto& screen = *static_cast<TerminalScreen*>(user);
            screen.cursor_ = position;
            screen.cursorVisible_ = visible != 0;
            return 1;
        },
        .settermprop = [](VTermProp prop, VTermValue* value, void* user) {
            auto& screen = *static_cast<TerminalScreen*>(user);
            if (prop == VTERM_PROP_ALTSCREEN) {
                screen.alternate_ = value->boolean != 0;
                screen.scroll_ = 0;
            } else if (prop == VTERM_PROP_CURSORVISIBLE) {
                screen.cursorVisible_ = value->boolean != 0;
            }
            return 1;
        },
        .sb_pushline = [](int columns, const VTermScreenCell* cells, void* user) {
            auto& screen = *static_cast<TerminalScreen*>(user);
            if (screen.history_.size() == 512) screen.history_.pop_front();
            screen.history_.emplace_back(cells, cells + columns);
            if (screen.scroll_) screen.scroll(1);
            return 1;
        },
        .sb_clear = [](void* user) {
            auto& screen = *static_cast<TerminalScreen*>(user);
            screen.history_.clear();
            screen.scroll_ = 0;
            return 1;
        }
    };
    vterm_screen_set_callbacks(screen_, &callbacks, this);
    vterm_screen_enable_altscreen(screen_, 1);
    vterm_screen_enable_reflow(screen_, true);
    vterm_screen_reset(screen_, 1);
    return {};
}

void TerminalScreen::close() {
    process_.close();
    if (terminal_) vterm_free(terminal_);
    terminal_ = nullptr;
    screen_ = nullptr;
    history_.clear();
    pending_.clear();
    cursor_ = {};
    rows_ = columns_ = scroll_ = 0;
    alternate_ = false;
    cursorVisible_ = true;
}

void TerminalScreen::poll() {
    if (!terminal_ || !running()) return;
    std::array<char, 8192> bytes;
    for (unsigned i = 0; i < 4; ++i) {
        const auto count = process_.read(bytes);
        if (!count) break;
        vterm_input_write(terminal_, bytes.data(), count);
    }
    pending_.erase(0, process_.write(pending_));
    vterm_screen_flush_damage(screen_);
}

void TerminalScreen::resize(int rows, int columns) {
    if (!terminal_ || (rows == rows_ && columns == columns_)) return;
    rows_ = rows;
    columns_ = columns;
    vterm_set_size(terminal_, rows, columns);
    process_.resize(rows, columns);
}

void TerminalScreen::key(VTermKey key, VTermModifier modifiers) {
    if (!running()) return;
    scroll_ = 0;
    vterm_keyboard_key(terminal_, key, modifiers);
}

void TerminalScreen::character(unsigned value, VTermModifier modifiers) {
    if (!running()) return;
    scroll_ = 0;
    vterm_keyboard_unichar(terminal_, value, modifiers);
}

void TerminalScreen::paste(std::string_view text) {
    if (!running() || text.size() > 64 * 1024 || pending_.size() + text.size() > 120 * 1024) return;
    scroll_ = 0;
    vterm_keyboard_start_paste(terminal_);
    pending_.append(text);
    vterm_keyboard_end_paste(terminal_);
}

void TerminalScreen::focus(bool active) {
    if (!running()) return;
    auto* state = vterm_obtain_state(terminal_);
    if (active) vterm_state_focus_in(state);
    else vterm_state_focus_out(state);
}

void TerminalScreen::scroll(int lines) {
    if (!alternate_)
        scroll_ = std::clamp(scroll_ + lines, 0, int(history_.size()));
}

bool TerminalScreen::cell(int row, int column, VTermScreenCell& output) const {
    if (!screen_) return false;
    row -= scroll_;
    if (row >= 0) return vterm_screen_get_cell(screen_, {row, column}, &output);
    const auto& line = history_[int(history_.size()) + row];
    if (column >= int(line.size())) return false;
    output = line[column];
    return true;
}

unsigned TerminalScreen::color(VTermColor value) const {
    if (VTERM_COLOR_IS_DEFAULT_FG(&value)) return 0xebebeb;
    if (VTERM_COLOR_IS_DEFAULT_BG(&value)) return 0x1b1b1b;
    vterm_screen_convert_color_to_rgb(screen_, &value);
    return (unsigned(value.rgb.red) << 16) | (unsigned(value.rgb.green) << 8) | value.rgb.blue;
}

bool TerminalScreen::cursor(VTermPos& position) const {
    position = cursor_;
    return running() && cursorVisible_ && !scroll_;
}
}
