#pragma once

#include "CodeDocument.hpp"
#include <SDL3/SDL.h>
#include <mutex>

namespace Editor {
class TextInput {
    bool tracking_{};

  public:
    struct Input {
        SDL_KeyboardEvent key{};
        std::string text;
    };

  private:
    std::mutex mutex_;
    std::vector<Input> queue_;

  public:
    static bool SDLCALL capture(void* context, SDL_Event* event) {
        if (event->type != SDL_EVENT_TEXT_INPUT && event->type != SDL_EVENT_KEY_DOWN)
            return true;
        auto& tool = *static_cast<TextInput*>(context);
        std::lock_guard lock(tool.mutex_);
        if (event->type == SDL_EVENT_TEXT_INPUT)
            tool.queue_.push_back({{}, event->text.text});
        if (event->type == SDL_EVENT_KEY_DOWN)
            tool.queue_.push_back({event->key, {}});
        return true;
    }
    void listen(bool on) {
        if (on == tracking_)
            return;
        tracking_ = on;
        if (on)
            SDL_AddEventWatch(capture, this);
        else
            SDL_RemoveEventWatch(capture, this);
        if (auto* window = SDL_GetKeyboardFocus()) {
            if (on)
                SDL_StartTextInput(window);
            else
                SDL_StopTextInput(window);
        }
        std::lock_guard lock(mutex_);
        queue_.clear();
    }
    ~TextInput() { listen(false); }
    std::vector<Input> take() {
        std::vector<Input> result;
        std::lock_guard lock(mutex_);
        result.swap(queue_);
        return result;
    }
    static void insert(CodeDocument& d, std::string value, bool single) {
        value = CodeDocument::normalize(std::move(value));
        if (single) {
            if (value.size() + d.text.size() - d.selection().size() > 4096)
                return;
            for (auto& ch : value)
                if (ch == '\n' || ch == '\t')
                    ch = ' ';
        }
        d.replace(std::move(value));
    }
    static void edit(CodeDocument& d, SDL_KeyboardEvent e, bool single = false) {
        auto p = d.cursor;
        auto code = e.scancode;
        bool shift = e.mod & SDL_KMOD_SHIFT;
        if (e.mod & SDL_KMOD_CTRL) {
            if (code == SDL_SCANCODE_A) {
                d.move(0);
                d.move(d.text.size(), true);
            }
            if (code == SDL_SCANCODE_C || code == SDL_SCANCODE_X) {
                if (d.anchor != p && SDL_SetClipboardText(d.selection().c_str()) && code == SDL_SCANCODE_X)
                    d.replace("");
            }
            if (code == SDL_SCANCODE_V) {
                auto* text = SDL_GetClipboardText();
                if (text && *text)
                    insert(d, text, single);
                SDL_free(text);
            }
            if (code == SDL_SCANCODE_Z)
                d.undo(shift);
            if (code == SDL_SCANCODE_Y)
                d.undo(true);
            return;
        }
        switch (code) {
        case SDL_SCANCODE_HOME:
            d.move(d.begin(p), shift);
            break;
        case SDL_SCANCODE_END:
            d.move(d.end(p), shift);
            break;
        case SDL_SCANCODE_LEFT:
            d.move(d.prev(p), shift);
            break;
        case SDL_SCANCODE_RIGHT:
            d.move(d.next(p), shift);
            break;
        case SDL_SCANCODE_BACKSPACE:
        case SDL_SCANCODE_DELETE:
            if (d.anchor == p)
                d.anchor = code == SDL_SCANCODE_DELETE ? d.next(p) : d.prev(p);
            d.replace("");
            break;
        default:
            break;
        }
    }
};
}
