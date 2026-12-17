#pragma once

#include <cstdint>
#include <format>
#include <source_location>
#include <string_view>

namespace Alpha::MetaLogger {

enum class Level { Tiding, Scribe, Omen, Lament, Alarm, Doom };

struct Message {
    Level level;
    std::string_view file;
    std::uint32_t line;
    std::string_view function;
    std::string_view text;
};

}

namespace Alpha {

class Chronicler final {
    using Sink = void (*)(const MetaLogger::Message&);
    Sink sink_;
    void write(MetaLogger::Level, std::source_location, std::string_view, std::format_args) const;
public:
    explicit constexpr Chronicler(Sink sink) : sink_(sink) {}

    template<class... Args>
    void tiding(std::format_string<Args...> format,
                std::source_location loc = std::source_location::current(), Args&&... args) const {
        write(MetaLogger::Level::Tiding, loc, format.get(), std::make_format_args(args...));
    }

    template<class... Args>
    void scribe(std::format_string<Args...> format,
                std::source_location loc = std::source_location::current(), Args&&... args) const {
        write(MetaLogger::Level::Scribe, loc, format.get(), std::make_format_args(args...));
    }

    template<class... Args>
    void omen(std::format_string<Args...> format,
                std::source_location loc = std::source_location::current(), Args&&... args) const {
        write(MetaLogger::Level::Omen, loc, format.get(), std::make_format_args(args...));
    }

    template<class... Args>
    void lament(std::format_string<Args...> format,
                std::source_location loc = std::source_location::current(), Args&&... args) const {
        write(MetaLogger::Level::Lament, loc, format.get(), std::make_format_args(args...));
    }

    template<class... Args>
    void alarm(std::format_string<Args...> format,
                std::source_location loc = std::source_location::current(), Args&&... args) const {
        write(MetaLogger::Level::Alarm, loc, format.get(), std::make_format_args(args...));
    }

    template<class... Args>
    void doom(std::format_string<Args...> format,
                std::source_location loc = std::source_location::current(), Args&&... args) const {
        write(MetaLogger::Level::Doom, loc, format.get(), std::make_format_args(args...));
    }
};

}
