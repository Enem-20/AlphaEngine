#pragma once

#include "modules/Library.hpp"

namespace Alpha::Engine::detail {

inline std::string utf8(const fs::path& path) {
    auto u8 = path.u8string();
    return {u8.begin(), u8.end()};
}

inline Result<fs::path> absolutePath(const fs::path& path, bool normalize = true) {
    std::error_code error;
    if (path.native().find(fs::path::value_type{}) != fs::path::string_type::npos)
        return fail("Invalid path");
    auto absolute = fs::absolute(path, error);
    if (error) return fail("Cannot resolve " + utf8(path) + ": " + error.message());
    return normalize ? absolute.lexically_normal() : absolute;
}

}
