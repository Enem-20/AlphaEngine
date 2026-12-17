#include <Alpha/Engine/GameDevice.hpp>
#include <Alpha/Engine/GameWindows.hpp>

namespace Alpha::Engine {

Windows GameWindows::service() const noexcept {
    return device_ ? device_->windowService_ : Windows(nullptr);
}

std::size_t GameWindows::count() const noexcept { return service().count(); }
Result<GameWindow> GameWindows::main() const { return service().main(); }
Result<GameWindow> GameWindows::focused() const { return service().focused(); }
Result<GameWindow> GameWindows::get(std::uint32_t id) const { return service().get(id); }
Result<GameWindow> GameWindows::create(const char* title, std::uint32_t width, std::uint32_t height) const {
    if (!title) return fail("Invalid window title");
    return service().create(title, width, height);
}

}
