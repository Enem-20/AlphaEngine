#pragma once

#include <algorithm>
#include <string_view>

namespace Alpha::Engine::Authoring {
inline bool materialPath(std::string_view path) {
    if (path.empty())
        return true;
    return path.size() < 160 && path.starts_with("materials/") && path.size() > 14 &&
           path.ends_with(".mat") && !path.contains("..") && !path.contains("//") && !path.contains("/./") &&
           std::ranges::none_of(path, [](unsigned char c) { return c < 32 || c == '\\' || c == ':' || c == ';'; });
}

inline bool originName(std::string_view key) {
    return key.size() > 12 && key.size() < 96 && key.ends_with(".origin.json") && !key.contains("..") &&
           !key.starts_with('/') && !key.starts_with("./") && !key.contains("//") && !key.contains("/./") &&
           !key.ends_with("/.origin.json") &&
           std::ranges::none_of(key, [](unsigned char ch) {
               return ch < 32 || ch == '\\' || ch == ':' || ch == ';';
           });
}

inline bool modelPath(std::string_view path) {
    return path.starts_with("models/") && path.size() < 96 &&
        (path.ends_with(".obj") || path.ends_with(".fbx") || path.ends_with(".amesh")) && !path.contains("..") &&
        !path.contains("//") && !path.contains("/./") &&
        std::ranges::none_of(path, [](unsigned char c) { return c < 32 || c == '\\' || c == ':' || c == ';'; });
}
}
