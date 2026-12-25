#pragma once

#include <Alpha/Contracts/Graphics.hpp>
#include <Alpha/Contracts/Result.hpp>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#if defined(ALPHA_STATIC_ENGINE)
#  define ALPHA_CONTRACTS_API
#elif defined(_WIN32)
#  ifdef ALPHA_ENGINE_BUILD
#    define ALPHA_CONTRACTS_API __declspec(dllexport)
#  else
#    define ALPHA_CONTRACTS_API __declspec(dllimport)
#  endif
#elif defined(__GNUC__) || defined(__clang__)
#  define ALPHA_CONTRACTS_API __attribute__((visibility("default")))
#else
#  define ALPHA_CONTRACTS_API
#endif

namespace Alpha::Engine {

using WindowId = std::uint32_t;

enum class Key : std::uint16_t {
    Unknown = 0,
    A = 4, B, C, D, E, F, G, H, I, J, K, L, M, N, O, P, Q, R, S, T, U, V, W, X, Y, Z,
    Digit1 = 30, Digit2, Digit3, Digit4, Digit5, Digit6, Digit7, Digit8, Digit9, Digit0,
    Enter = 40, Escape, Backspace, Tab, Space, Minus, Equals, LeftBracket, RightBracket, Backslash,
    NonUSHash, Semicolon, Apostrophe, Grave, Comma, Period, Slash, CapsLock,
    F1 = 58, F2, F3, F4, F5, F6, F7, F8, F9, F10, F11, F12,
    PrintScreen = 70, ScrollLock, Pause, Insert, Home, PageUp, Delete, End, PageDown,
    Right, Left, Down, Up, NumLock, NumpadDivide, NumpadMultiply, NumpadMinus, NumpadPlus,
    NumpadEnter, Numpad1, Numpad2, Numpad3, Numpad4, Numpad5, Numpad6, Numpad7, Numpad8,
    Numpad9, Numpad0, NumpadPeriod,
    LeftCtrl = 224, LeftShift, LeftAlt, LeftSuper, RightCtrl, RightShift, RightAlt, RightSuper
};

[[nodiscard]] ALPHA_CONTRACTS_API Key keyFromName(std::string_view name) noexcept;

enum class KeyModifier : std::uint8_t { None = 0, Shift = 1, Control = 2, Alt = 4, Super = 8, Mode = 16 };

constexpr KeyModifier operator|(KeyModifier left, KeyModifier right) noexcept {
    return static_cast<KeyModifier>(static_cast<std::uint8_t>(left) | static_cast<std::uint8_t>(right));
}

constexpr bool operator&(KeyModifier value, KeyModifier modifier) noexcept {
    return (static_cast<std::uint8_t>(value) & static_cast<std::uint8_t>(modifier)) != 0;
}

constexpr bool hasModifier(KeyModifier value, KeyModifier modifier) noexcept {
    return (static_cast<std::uint8_t>(value) & static_cast<std::uint8_t>(modifier)) != 0;
}

enum class MouseButton : std::uint8_t { None = 0, Left = 1, Middle = 2, Right = 3 };
enum class CursorShape : std::uint8_t { Arrow, Text, ResizeHorizontal, ResizeVertical, Hand, Crosshair };
enum class InputEventType : std::uint8_t {
    KeyDown, KeyUp, Text, MouseDown, MouseUp, MouseMotion, MouseWheel, FileDrop, FocusLost
};

struct InputEvent {
    InputEventType type{};
    Key key{};
    KeyModifier modifiers{};
    MouseButton button{};
    std::uint8_t clicks{};
    bool repeat{};
    char32_t character{};
    float x{}, y{}, deltaX{}, deltaY{}, wheelX{}, wheelY{};
    std::string text;
};

namespace detail {
struct WindowInfo {
    WindowId id{};
    std::uint32_t width{}, height{};
    Camera2D camera{};
    std::uint64_t presented{};
    bool focused{};
};

struct WindowPresentation {
    PresentMode mode = PresentMode::Fifo;
    bool fullscreen{};
};

enum class WindowOp {
    Create, Title, Size, Camera, Close, Presentation, SetMode, SetFullscreen,
    Clipboard, TextInput, RelativeMouse, Cursor
};
struct WindowEdit {
    WindowOp op;
    WindowId id{};
    const char* title{};
    std::uint32_t width{}, height{};
    Camera2D camera{};
    PresentMode presentMode = PresentMode::Fifo;
    bool fullscreen{};
    bool enabled{};
    CursorShape cursor = CursorShape::Arrow;
    std::string_view text;
};

struct WindowInput {
    static constexpr std::size_t keyCount = 512;
    bool down[keyCount]{}, pressed[keyCount]{};
    std::uint8_t buttons{};
    std::string clipboard;
    std::vector<InputEvent> events;
};

using CopyTitle = void (*)(void*, const char*) noexcept;
using CopyEdit = void (*)(void*, const WindowEdit&) noexcept;
struct WindowService {
    void* context;
    std::size_t (*count)(void*) noexcept;
    WindowId (*select)(void*, bool focused) noexcept;
    bool (*read)(void*, WindowId, WindowInfo*, CopyTitle, void*) noexcept;
    bool (*key)(void*, WindowId, int, bool pressed) noexcept;
    const char* (*edit)(void*, WindowEdit&) noexcept;
    void (*drain)(void*, CopyEdit, void*) noexcept;
    void (*publish)(void*, WindowId, const char*, std::uint32_t, std::uint32_t, bool,
                    std::uint64_t, const WindowInput&) noexcept;
    void (*publishPresentation)(void*, WindowId, PresentMode, bool) noexcept;
    const char* (*readPresentation)(void*, WindowId, bool active, WindowPresentation*) noexcept;
    bool (*readPointer)(void*, WindowId, PointerState*) noexcept = nullptr;
    void (*publishWithPointer)(void*, WindowId, const char*, std::uint32_t, std::uint32_t, bool,
                               std::uint64_t, const WindowInput&, const PointerState&,
                               std::string_view) noexcept = nullptr;
    bool (*readInput)(void*, WindowId, WindowInput*) noexcept = nullptr;
};
}

class Windows;

class Window {
public:
    WindowId id() const noexcept { return id_; }
    bool isOpen() const noexcept { return api_->read(api_->context, id_, nullptr, nullptr, nullptr); }
    bool isFocused() const noexcept {
        detail::WindowInfo info;
        return api_->read(api_->context, id_, &info, nullptr, nullptr) && info.focused;
    }
    bool isKeyDown(int key) const noexcept { return api_->key(api_->context, id_, key, false); }
    bool isKeyPressed(int key) const noexcept { return api_->key(api_->context, id_, key, true); }
    bool isKeyDown(Key key) const noexcept { return isKeyDown(static_cast<int>(key)); }
    bool isKeyPressed(Key key) const noexcept { return isKeyPressed(static_cast<int>(key)); }
    [[nodiscard]] Result<detail::WindowInput> input() const {
        detail::WindowInput result;
        if (!api_->readInput) return fail("Window input unavailable");
        if (!api_->readInput(api_->context, id_, &result)) return fail("Window is closed");
        return result;
    }
    [[nodiscard]] Result<std::string> clipboardText() const {
        return input().transform([](const auto& state) { return state.clipboard; });
    }
    [[nodiscard]] Result<PointerState> pointer() const {
        PointerState result;
        if (!api_->readPointer) return fail("Pointer input unavailable");
        if (!api_->readPointer(api_->context, id_, &result)) return fail("Window is closed");
        return result;
    }
    [[nodiscard]] Result<std::string> title() const {
        std::string result;
        auto copy = [](void* out, const char* text) noexcept { *static_cast<std::string*>(out) = text; };
        if (!api_->read(api_->context, id_, nullptr, copy, &result)) return fail("Window is closed");
        return result;
    }
    [[nodiscard]] Result<std::uint32_t> width() const { return field(&detail::WindowInfo::width); }
    [[nodiscard]] Result<std::uint32_t> height() const { return field(&detail::WindowInfo::height); }
    [[nodiscard]] Result<Camera2D> camera() const { return field(&detail::WindowInfo::camera); }
    [[nodiscard]] Result<std::uint64_t> presentedFrames() const { return field(&detail::WindowInfo::presented); }

    [[nodiscard]] Result<bool> vsync() const {
        return presentation(false).transform([](auto p) { return p.mode != PresentMode::Immediate; });
    }
    [[nodiscard]] Result<bool> fullscreen() const {
        return presentation(false).transform([](auto p) { return p.fullscreen; });
    }
    [[nodiscard]] Result<std::string_view> presentMode() const {
        return presentation(false).transform([](auto p) { return presentModeName(p.mode); });
    }
    [[nodiscard]] Result<std::string_view> activePresentMode() const {
        return presentation(true).transform([](auto p) { return presentModeName(p.mode); });
    }
    [[nodiscard]] Result<bool> isFullscreen() const {
        return presentation(true).transform([](auto p) { return p.fullscreen; });
    }

    [[nodiscard]] Status setTitle(std::string_view title) const {
        if (title.contains('\0')) return fail("Invalid window title");
        const std::string text(title);
        return edit({detail::WindowOp::Title, id_, text.c_str()});
    }
    [[nodiscard]] Status setSize(std::uint32_t width, std::uint32_t height) const {
        return edit({detail::WindowOp::Size, id_, nullptr, width, height});
    }
    [[nodiscard]] Status setCamera(float x, float y) const { return setCamera(x, y, 1); }
    [[nodiscard]] Status setCamera(float x, float y, float zoom) const {
        return edit({.op = detail::WindowOp::Camera, .id = id_, .camera = {x, y, zoom}});
    }
    [[nodiscard]] Status setVsync(bool enabled) const {
        return edit({.op = detail::WindowOp::SetMode, .id = id_,
                     .presentMode = enabled ? PresentMode::Fifo : PresentMode::Immediate});
    }
    [[nodiscard]] Status setTextInput(bool enabled) const {
        return edit({.op = detail::WindowOp::TextInput, .id = id_, .enabled = enabled});
    }
    [[nodiscard]] Status setRelativeMouseMode(bool enabled) const {
        return edit({.op = detail::WindowOp::RelativeMouse, .id = id_, .enabled = enabled});
    }
    [[nodiscard]] Status setCursor(CursorShape cursor) const {
        return edit({.op = detail::WindowOp::Cursor, .id = id_, .cursor = cursor});
    }
    [[nodiscard]] Status setClipboardText(std::string_view text) const {
        if (text.contains('\0')) return fail("Invalid clipboard text");
        return edit({.op = detail::WindowOp::Clipboard, .id = id_, .text = text});
    }
    [[nodiscard]] Status setFullscreen(bool enabled) const {
        return edit({.op = detail::WindowOp::SetFullscreen, .id = id_, .fullscreen = enabled});
    }
    [[nodiscard]] Status setPresentMode(std::string_view name) const {
        auto mode = parsePresentMode(name);
        if (!mode) return std::unexpected(std::move(mode).error());
        return edit({.op = detail::WindowOp::SetMode, .id = id_, .presentMode = *mode});
    }
    [[nodiscard]] Status close() const { return edit({detail::WindowOp::Close, id_}); }

private:
    friend class Windows;
    const detail::WindowService* api_;
    WindowId id_;
    Window(const detail::WindowService* api, WindowId id) : api_(api), id_(id) {}

    template<class T> Result<T> field(T detail::WindowInfo::*member) const {
        detail::WindowInfo info;
        if (!api_->read(api_->context, id_, &info, nullptr, nullptr)) return fail("Window is closed");
        return info.*member;
    }
    Result<detail::WindowPresentation> presentation(bool active) const {
        detail::WindowPresentation result;
        if (auto* error = api_->readPresentation(api_->context, id_, active, &result)) return fail(error);
        return result;
    }
    Status edit(detail::WindowEdit change) const {
        if (auto* error = api_->edit(api_->context, change)) return fail(error);
        return {};
    }
};

class Windows {
public:
    explicit Windows(const detail::WindowService* api) noexcept : api_(api) {}
    std::size_t count() const noexcept { return api_ ? api_->count(api_->context) : 0; }
    [[nodiscard]] Result<Window> main() const { return select(false); }
    [[nodiscard]] Result<Window> focused() const { return select(true); }
    [[nodiscard]] Result<Window> get(WindowId id) const {
        if (!api_ || !api_->read(api_->context, id, nullptr, nullptr, nullptr))
            return fail("Unknown window ID");
        return Window(api_, id);
    }
    [[nodiscard]] Result<Window> create(std::string_view title, std::uint32_t width, std::uint32_t height) const {
        if (!api_) return fail("Window service unavailable");
        if (title.contains('\0')) return fail("Invalid window title");
        const std::string text(title);
        detail::WindowEdit change{detail::WindowOp::Create, 0, text.c_str(), width, height};
        if (auto* error = api_->edit(api_->context, change)) return fail(error);
        return Window(api_, change.id);
    }
private:
    const detail::WindowService* api_;
    Result<Window> select(bool focused) const {
        const WindowId id = api_ ? api_->select(api_->context, focused) : 0;
        if (!id) return fail(focused ? "No focused window" : "No main window");
        return Window(api_, id);
    }
};
}
