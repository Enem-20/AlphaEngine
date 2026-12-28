#pragma once

#include "Surface.hpp"
#include <charconv>
#include <cmath>
#include <limits>

namespace Editor {
struct InspectorNumber {
    double step{.01}, minimum{-std::numeric_limits<double>::max()}, maximum{std::numeric_limits<double>::max()};
    bool integral{};

    static InspectorNumber integer(double min = std::numeric_limits<int>::min(),
                                   double max = std::numeric_limits<int>::max()) {
        return {.25, min, max, true};
    }
    static std::string text(double value, bool compact = false) {
        char buffer[48];
        if (compact && std::abs(value) <= std::numeric_limits<float>::max() && double(float(value)) == value) {
            const auto result = std::to_chars(buffer, buffer + sizeof(buffer), float(value));
            return {buffer, result.ptr};
        }
        const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value, std::chars_format::general, 15);
        return {buffer, result.ptr};
    }
    std::string hint() const {
        const std::string kind = integral ? "Whole number" : "Number";
        if (minimum == -std::numeric_limits<double>::max() && maximum == std::numeric_limits<double>::max())
            return kind + " required";
        return kind + " from " + text(minimum) + " to " + text(maximum);
    }
};

class InspectorMotion {
    InspectorNumber number_;
    double start_{}, offset_{};
    float x_{}, lastX_{};
    bool moved_{};

  public:
    static double speed(Window* window) {
        using Alpha::Engine::Key;
        if (!window) return 1;
        if (window->isKeyDown(Key::LeftShift) || window->isKeyDown(Key::RightShift)) return 10;
        return window->isKeyDown(Key::LeftAlt) || window->isKeyDown(Key::RightAlt) ? .1 : 1.;
    }
    void begin(const PointerState& mouse, double value, InspectorNumber number) {
        start_ = value;
        number_ = number;
        x_ = lastX_ = mouse.hasEdgePositions ? mouse.pressX : mouse.x;
        offset_ = 0;
        moved_ = false;
    }
    bool moved() const { return moved_; }
    double update(float x, double speed) {
        offset_ += (x - lastX_) * number_.step * speed;
        lastX_ = x;
        moved_ |= std::abs(x - x_) >= 3;
        if (!moved_ || std::abs(offset_) < 1e-12) return start_;
        constexpr double precision = 1e9;
        auto value = start_ + offset_;
        if (number_.integral) value = std::round(value);
        else if (std::abs(value) < precision) value = std::round(value * precision) / precision;
        return std::clamp(value, number_.minimum, number_.maximum);
    }
};
}
