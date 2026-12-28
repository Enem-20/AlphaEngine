#pragma once

#include <Alpha/Contracts/Host.hpp>
#include <concepts>
#include <variant>

namespace Alpha::Engine::Render {

template<class T>
concept DesktopDriver = requires(T& driver, const Host& host, GraphicsBackend request) {
    { T::accepts(request) } -> std::same_as<bool>;
    { driver.open(host) } -> std::same_as<Status>;
    { driver.info() } -> std::same_as<GraphicsInfo>;
    { T::usesSpirv } -> std::convertible_to<bool>;
};

// Order determines the automatic fallback policy. An explicit request never
// falls through to another driver, including after a failed open.
template<DesktopDriver... Drivers>
class BackendChoice {
    std::variant<std::monostate, Drivers...> selected_;
    bool suspended_{};
public:
    Status open(const Host& host, const auto&... args) {
        const auto request = host.graphics.backend;
        Status status = fail("Requested graphics backend unavailable in this build");
        auto tryDriver = [&]<class Driver>() {
            if (request != GraphicsBackend::Auto && !Driver::accepts(request)) return false;
            auto& driver = selected_.template emplace<Driver>();
            status = driver.open(host, args...);
            if (status) return true;
            selected_.template emplace<std::monostate>();
            if (request != GraphicsBackend::Auto) return true;
            if (host.log) host.log(host.context, status.error().c_str());
            return false;
        };
        suspended_ = false;
        (void)(tryDriver.template operator()<Drivers>() || ...);
        return status;
    }

    template<class T, class F> T visit(this auto& self, T empty, F&& run) {
        if (self.suspended_) return empty;
        return std::visit([&](auto& driver) -> T {
            if constexpr (std::same_as<std::remove_cvref_t<decltype(driver)>, std::monostate>) return empty;
            else return run(driver);
        }, self.selected_);
    }

    GraphicsInfo info() const noexcept {
        return visit(GraphicsInfo{}, [](const auto& driver) { return driver.info(); });
    }
    bool usesSpirv() const noexcept {
        return visit(false, []<class D>(const D&) { return D::usesSpirv; });
    }
    bool suspend() noexcept {
        suspended_ = suspended_ || visit(false, [](auto& driver) {
            if constexpr (requires { driver.suspendForReload(); }) return driver.suspendForReload();
            return false;
        });
        return suspended_;
    }
    Status resume(const Host& host, const auto&... args) {
        if (!suspended_) return fail("Renderer is not suspended");
        suspended_ = false;
        auto status = visit(Status{fail("No graphics driver")}, [&](auto& driver) { return driver.open(host, args...); });
        suspended_ = !status;
        return status;
    }
};

}
