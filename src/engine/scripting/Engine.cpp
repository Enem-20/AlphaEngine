#include "api/Engine.hpp"
#include "core/World.hpp"

using Alpha::Engine::NativeContext;

void Log::info(const NativeContext& context, const std::string& message) noexcept {
    context.host.log(context.host.context, message.c_str());
}

void Application::requestQuit(const NativeContext& context) noexcept {
    context.host.requestQuit(context.host.context);
}

bool Application::isHeadless(const NativeContext& context) noexcept { return context.host.headless; }
std::string Window::title(const NativeContext& context) noexcept {
    auto main = context.host.windows().main();
    return main ? main->title().value_or(context.host.windowTitle) : context.host.windowTitle;
}
std::uint32_t Window::width(const NativeContext& context) noexcept {
    auto main = context.host.windows().main();
    return main ? main->width().value_or(context.host.width) : context.host.width;
}
std::uint32_t Window::height(const NativeContext& context) noexcept {
    auto main = context.host.windows().main();
    return main ? main->height().value_or(context.host.height) : context.host.height;
}
std::size_t Jobs::workerCount(const NativeContext& context) noexcept { return context.host.jobs.workerCount; }

std::size_t Jobs::workerIndex(const NativeContext& context) noexcept {
    return context.host.jobs.workerIndex();
}

bool Scene::load(const NativeContext& context, std::string path) noexcept {
    auto& world = *static_cast<Alpha::Engine::detail::World*>(context.state);
    if (!world.acceptingScene || path.empty() || path.find('\0') != path.npos) return false;
    const auto name = std::string_view(path).substr(path.find_last_of("/\\") + 1);
    if (name.empty() || name == "." || name == "..") return false;
    if (name.find('.') == name.npos) path += ".asav";
    auto* request = new (std::nothrow) std::string(std::move(path));
    if (!request) return false;
    std::string* empty = nullptr;
    if (world.pendingScene.compare_exchange_strong(empty, request, std::memory_order_release)) return true;
    delete request;
    return false;
}
