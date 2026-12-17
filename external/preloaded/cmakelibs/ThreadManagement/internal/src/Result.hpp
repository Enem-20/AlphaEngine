#pragma once

#include <expected>
#include <string>
#include <utility>

namespace Alpha::Threading {

template<class T = void> using Result = std::expected<T, std::string>;
using Status = Result<void>;

inline std::unexpected<std::string> fail(std::string message) {
    return std::unexpected(std::move(message));
}

}
