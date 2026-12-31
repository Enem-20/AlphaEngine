#include "WindowRegistry.hpp"
#include "DebugWindowInput.hpp"
#include <cmath>
#include <limits>
#include <mutex>

namespace Alpha::Engine::detail {
namespace {
WindowRegistry& registry(void* data) noexcept { return *static_cast<WindowRegistry*>(data); }

bool validSize(std::uint32_t width, std::uint32_t height) noexcept {
    constexpr auto max = std::numeric_limits<int>::max();
    return width && height && width <= max && height <= max;
}
}

WindowRegistry::WindowRegistry(std::atomic_bool& quit)
    : service{this,
        [](void* data) noexcept {
            auto& self = registry(data);
            std::shared_lock lock(self.mutex_);
            return self.open_;
        },
        [](void* data, bool focused) noexcept {
            auto& self = registry(data);
            std::shared_lock lock(self.mutex_);
            return focused ? (self.muted_ ? WindowId{} : self.focus_) : self.primary_;
        },
        [](void* data, WindowId id, WindowInfo* out, CopyTitle copy, void* target) noexcept {
            auto& self = registry(data);
            std::shared_lock lock(self.mutex_);
            const auto it = self.entries_.find(id);
            if (it == self.entries_.end() || it->second.closed) return false;
            if (out) *out = it->second.info;
            if (out && self.muted_) out->focused = false;
            if (copy) copy(target, it->second.title.c_str());
            return true;
        },
        [](void* data, WindowId id, int key, bool pressed) noexcept {
            if (key <= 0 || static_cast<std::size_t>(key) >= WindowInput::keyCount) return false;
            auto& self = registry(data);
            std::shared_lock lock(self.mutex_);
            if (self.muted_) return false;
            const auto it = self.entries_.find(id);
            if (it == self.entries_.end() || it->second.closed) return false;
            const auto& input = it->second.input;
            return pressed ? input.pressed[key] : input.down[key];
        },
        [](void* data, WindowEdit& edit) noexcept { return registry(data).edit(edit); },
        [](void* data, CopyEdit copy, void* target) noexcept { registry(data).drain(copy, target); },
        [](void* data, WindowId id, const char* title, std::uint32_t width, std::uint32_t height,
           bool focused, std::uint64_t frames, const WindowInput& input) noexcept {
            registry(data).publish(id, title, width, height, focused, frames, input);
        },
        [](void* data, WindowId id, PresentMode mode, bool fullscreen) noexcept {
            registry(data).publishPresentation(id, mode, fullscreen);
        },
        [](void* data, WindowId id, bool active, WindowPresentation* out) noexcept -> const char* {
            auto& self = registry(data);
            std::shared_lock lock(self.mutex_);
            const auto it = self.entries_.find(id);
            if (it == self.entries_.end() || it->second.closed) return "Window is closed";
            const auto& entry = it->second;
            if (active && !entry.active) return "Window presentation has not been published yet";
            *out = active ? *entry.active : entry.requested;
            return nullptr;
        },
        [](void* data, WindowId id, PointerState* out) noexcept {
            auto& self = registry(data);
            std::shared_lock lock(self.mutex_);
            const auto it = self.entries_.find(id);
            if (it == self.entries_.end() || it->second.closed) return false;
            *out = it->second.pointer;
            if (self.muted_) *out = {.drawableWidth = out->drawableWidth, .drawableHeight = out->drawableHeight};
            return true;
        },
        [](void* data, WindowId id, const char* title, std::uint32_t width, std::uint32_t height,
           bool focused, std::uint64_t frames, const WindowInput& input, const PointerState& pointer,
           std::string_view clipboard) noexcept {
            registry(data).publish(id, title, width, height, focused, frames, input, pointer, clipboard);
        },
        [](void* data, WindowId id, WindowInput* out) noexcept {
            auto& self = registry(data);
            std::shared_lock lock(self.mutex_);
            const auto it = self.entries_.find(id);
            if (it == self.entries_.end() || it->second.closed) return false;
            if (self.muted_) *out = {};
            else *out = it->second.input;
            return true;
        }}, quit_(quit) {}

WindowRegistry::~WindowRegistry() = default;

void WindowRegistry::muteInput(bool muted) {
    std::unique_lock lock(mutex_);
    muted_ = muted;
}

WindowId WindowRegistry::add(const char* title, std::uint32_t width, std::uint32_t height,
                             WindowPresentation requested) {
    if (!next_) return 0;
    const auto id = next_++;
    auto& entry = entries_[id];
    entry.info.id = id;
    entry.setSize(width, height);
    entry.requested = requested;
    entry.title = title;
    ++open_;
    dirty_ = true;
    return id;
}

void WindowRegistry::connect(const char* title, std::uint32_t width, std::uint32_t height,
                             PresentMode mode, bool fullscreen) {
    std::unique_lock lock(mutex_);
    if (!primary_) {
        primary_ = add(title, width, height, {mode, fullscreen});
        debugInput_ = DebugWindowInput::open();
    }
    focus_ = 0;
    for (auto& [_, entry] : entries_) {
        entry.create = true;
        entry.input = {};
        entry.pointer = {};
        entry.textInput = entry.relativeMouse = false;
        entry.cursor = CursorShape::Arrow;
        entry.active.reset();
        entry.publishedSize = false;
        entry.info.width = entry.windowedWidth;
        entry.info.height = entry.windowedHeight;
        entry.info.focused = false;
        entry.info.presented = 0;
    }
    dirty_ = true;
}

void WindowRegistry::disconnect() {
    std::unique_lock lock(mutex_);
    debugInput_.reset();
    entries_.clear();
    primary_ = focus_ = 0;
    open_ = 0;
    dirty_ = false;
}

void WindowRegistry::snapshotPrimary(std::uint32_t& width, std::uint32_t& height,
                                     PresentMode& mode, bool& fullscreen) const {
    std::shared_lock lock(mutex_);
    const auto it = entries_.find(primary_);
    if (it == entries_.end()) return;
    const auto& entry = it->second;
    width = entry.windowedWidth;
    height = entry.windowedHeight;
    mode = entry.requested.mode;
    fullscreen = entry.requested.fullscreen;
}

Status WindowRegistry::applyPrimary(std::uint32_t width, std::uint32_t height,
                                    PresentMode mode, bool fullscreen) {
    std::unique_lock lock(mutex_);
    const auto it = entries_.find(primary_);
    if (it == entries_.end()) return {};
    auto& entry = it->second;
    if (!validSize(width, height)) return fail("Invalid window size");
    if (mode > PresentMode::Immediate) return fail("Invalid present mode");
    const bool changePresentation = entry.requested.mode != mode || entry.requested.fullscreen != fullscreen;
    if (changePresentation) {
        entry.requested = {mode, fullscreen};
        entry.presentation = dirty_ = true;
    }
    if (entry.windowedWidth != width || entry.windowedHeight != height) {
        entry.setSize(width, height);
        dirty_ = true;
    }
    return {};
}

const char* WindowRegistry::edit(WindowEdit& change) {
    using enum WindowOp;
    if ((change.op == Size || change.op == Create) && !validSize(change.width, change.height))
        return "Invalid window size";
    if ((change.op == Create || change.op == Title) && !change.title) return "Invalid window title";
    const auto& camera = change.camera;
    if (change.op == Camera && (!std::isfinite(camera.x) || !std::isfinite(camera.y) ||
        !std::isfinite(camera.zoom) || camera.zoom <= 0)) return "Invalid window camera";

    std::unique_lock lock(mutex_);
    if (!primary_) return "No active window renderer";
    if (change.op == Create) {
        change.id = add(change.title, change.width, change.height, {PresentMode::Immediate, false});
        return change.id ? nullptr : "Window ID space exhausted";
    }
    auto it = entries_.find(change.id);
    if (it == entries_.end() || it->second.closed) return "Window is closed";
    auto& entry = it->second;
    switch (change.op) {
    case Title:
        entry.title = change.title;
        entry.rename = true;
        break;
    case Size:
        entry.setSize(change.width, change.height);
        break;
    case Camera:
        entry.info.camera = camera;
        entry.moveCamera = true;
        break;
    case SetMode:
        if (change.presentMode > PresentMode::Immediate) return "Invalid present mode";
        entry.requested.mode = change.presentMode;
        entry.presentation = true;
        break;
    case SetFullscreen:
        entry.requested.fullscreen = change.fullscreen;
        entry.presentation = true;
        break;
    case Clipboard:
        entry.clipboardRequest.assign(change.text);
        entry.clipboardPending = true;
        break;
    case TextInput:
        entry.textInput = change.enabled;
        entry.textInputPending = true;
        break;
    case RelativeMouse:
        entry.relativeMouse = change.enabled;
        entry.relativeMousePending = true;
        break;
    case Cursor:
        if (change.cursor > CursorShape::Crosshair) return "Invalid cursor shape";
        entry.cursor = change.cursor;
        entry.cursorPending = true;
        break;
    case Close:
        if (primary_ == change.id) {
            quit_ = true;
            return nullptr;
        }
        if (focus_ == change.id) focus_ = 0;
        entry.closed = true;
        --open_;
        break;
    default:
        return "Invalid window operation";
    }
    dirty_ = true;
    return nullptr;
}

void WindowRegistry::drain(CopyEdit copy, void* target) {
    std::unique_lock lock(mutex_);
    if (!dirty_) return;
    for (auto it = entries_.begin(); it != entries_.end();) {
        auto& [id, entry] = *it;
        if (entry.closed) {
            if (!entry.create) copy(target, {WindowOp::Close, id});
            it = entries_.erase(it);
            continue;
        }
        auto send = [&](WindowOp op) {
            copy(target, {op, id, entry.title.c_str(), entry.windowedWidth, entry.windowedHeight,
                          entry.info.camera, entry.requested.mode, entry.requested.fullscreen});
        };
        if (entry.create) send(WindowOp::Create);
        else {
            if (entry.rename) send(WindowOp::Title);
            if (entry.resize) send(WindowOp::Size);
            if (entry.moveCamera) send(WindowOp::Camera);
            if (entry.presentation) send(WindowOp::Presentation);
        }
        if (entry.clipboardPending)
            copy(target, {.op = WindowOp::Clipboard, .id = id, .text = entry.clipboardRequest});
        if (entry.textInputPending)
            copy(target, {.op = WindowOp::TextInput, .id = id, .enabled = entry.textInput});
        if (entry.relativeMousePending)
            copy(target, {.op = WindowOp::RelativeMouse, .id = id, .enabled = entry.relativeMouse});
        if (entry.cursorPending)
            copy(target, {.op = WindowOp::Cursor, .id = id, .cursor = entry.cursor});
        entry.create = entry.rename = entry.resize = entry.moveCamera = entry.presentation = false;
        entry.clipboardPending = entry.textInputPending = entry.relativeMousePending = entry.cursorPending = false;
        ++it;
    }
    dirty_ = false;
}

void WindowRegistry::publish(WindowId id, const char* title, std::uint32_t width, std::uint32_t height,
                             bool focused, std::uint64_t frames, const WindowInput& input,
                             const PointerState& pointer, std::string_view clipboard) {
    std::unique_lock lock(mutex_);
    auto it = entries_.find(id);
    if (it == entries_.end() || it->second.closed) return;
    auto& entry = it->second;
    entry.publishedSize = !entry.resize && width && height;
    if (entry.publishedSize) {
        entry.info.width = width;
        entry.info.height = height;
    }
    if (!entry.rename && title && entry.title != title) entry.title = title;
    if (debugInput_ && id == primary_) {
        const int w = pointer.drawableWidth > 0 ? pointer.drawableWidth : int(entry.info.width);
        const int h = pointer.drawableHeight > 0 ? pointer.drawableHeight : int(entry.info.height);
        focused = debugInput_->poll(entry.input, entry.pointer, w, h, entry.info.focused);
    } else {
        entry.input = input;
        entry.pointer = pointer;
    }
    entry.input.clipboard.assign(clipboard);
    entry.info.presented = frames;
    entry.info.focused = focused;
    if (focused) focus_ = id;
    else if (focus_ == id) focus_ = 0;
}

void WindowRegistry::publishPresentation(WindowId id, PresentMode mode, bool fullscreen) {
    std::unique_lock lock(mutex_);
    const auto it = entries_.find(id);
    if (it == entries_.end() || it->second.closed) return;
    auto& entry = it->second;
    entry.active = {mode, fullscreen};
    if (entry.publishedSize && !fullscreen && !entry.requested.fullscreen && !entry.resize) {
        entry.windowedWidth = entry.info.width;
        entry.windowedHeight = entry.info.height;
    }
    entry.publishedSize = false;
}

}
