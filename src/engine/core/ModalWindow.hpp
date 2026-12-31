#pragma once
#include <Alpha/Engine/Export.hpp>
#include <Alpha/Contracts/Window.hpp>
#include <memory>
#include <span>

namespace Alpha::Engine {
// Minimal desktop modal for synchronous tools that cannot re-enter Runtime
// or submit a new game frame. All coordinates are in logical pixels. The
// platform pump keeps unrelated input in the host queue.
class ALPHA_API ModalWindow {
    struct State;
    std::unique_ptr<State> state_;
  public:
    ModalWindow();
    ~ModalWindow();
    ModalWindow(const ModalWindow&) = delete;
    ModalWindow& operator=(const ModalWindow&) = delete;

    [[nodiscard]] static bool onMainThread() noexcept;
    [[nodiscard]] bool open(std::string_view title, int width, int height);
    void close();
    void clear(unsigned rgb);
    void box(int x, int y, int width, int height, unsigned rgb);
    void text(int x, int y, unsigned rgb, const char* ascii);
    // False on close, host quit or presentation failure. The event span is
    // borrowed until the next present() or close().
    [[nodiscard]] bool present();
    [[nodiscard]] std::span<const InputEvent> events() const noexcept;
};
} // namespace Alpha::Engine
