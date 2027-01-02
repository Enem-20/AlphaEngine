#pragma once

#include <Alpha/Contracts/Window.hpp>
#include <atomic>
#include <map>
#include <memory>
#include <optional>
#include <shared_mutex>

namespace Alpha::Engine::detail {

class DebugWindowInput;

class WindowRegistry {
public:
    explicit WindowRegistry(std::atomic_bool& quit);
    ~WindowRegistry();
    void connect(const char* title, std::uint32_t width, std::uint32_t height,
                 PresentMode mode, bool fullscreen);
    void disconnect();
    // The game view temporarily masks input without modifying any window.
    // Readers still lock the registry when accessing published window data.
    void muteInput(bool muted) noexcept { muted_.store(muted, std::memory_order_release); }
    [[nodiscard]] bool inputMuted() const noexcept { return muted_.load(std::memory_order_acquire); }
    void snapshotPrimary(std::uint32_t& width, std::uint32_t& height, PresentMode& mode, bool& fullscreen) const;
    [[nodiscard]] Status applyPrimary(std::uint32_t width, std::uint32_t height, PresentMode mode, bool fullscreen);
    const WindowService service;

private:
    struct Entry {
        WindowInfo info;
        std::string title;
        WindowInput input;
        PointerState pointer;
        std::string clipboardRequest;
        std::uint32_t windowedWidth{}, windowedHeight{};
        WindowPresentation requested;
        std::optional<WindowPresentation> active;
        bool publishedSize{};
        bool create = true, rename{}, resize{}, moveCamera{}, presentation{}, closed{};
        bool clipboardPending{}, textInputPending{}, relativeMousePending{}, cursorPending{};
        bool textInput{}, relativeMouse{};
        CursorShape cursor = CursorShape::Arrow;

        void setSize(std::uint32_t width, std::uint32_t height) {
            info.width = windowedWidth = width;
            info.height = windowedHeight = height;
            resize = true;
        }
    };
    std::atomic_bool& quit_;
    mutable std::shared_mutex mutex_;
    std::map<WindowId, Entry> entries_;
    WindowId next_ = 1, primary_{}, focus_{};
    bool dirty_{};
    std::atomic_bool muted_{};
    std::size_t open_{};
    std::unique_ptr<DebugWindowInput> debugInput_;

    WindowId add(const char*, std::uint32_t, std::uint32_t, WindowPresentation);
    const char* edit(WindowEdit&);
    void drain(CopyEdit, void*);
    void publish(WindowId, const char*, std::uint32_t, std::uint32_t, bool,
                 std::uint64_t, const WindowInput&, const PointerState& = {}, std::string_view = {});
    void publishPresentation(WindowId, PresentMode, bool fullscreen);
};

}
