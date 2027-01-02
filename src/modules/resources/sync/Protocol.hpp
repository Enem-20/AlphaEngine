#pragma once
#include <openssl/hmac.h>
#include <openssl/sha.h>
#include <string>
#include <string_view>

namespace Alpha::Sync {
inline constexpr std::size_t maxPayload = 16 * 1024 * 1024;
inline constexpr std::string_view digits = "0123456789abcdef";

inline std::string hex(std::string_view bytes) {
    std::string result;
    result.reserve(bytes.size() * 2);
    for (unsigned char byte : bytes) {
        result += digits[byte >> 4];
        result += digits[byte & 15];
    }
    return result;
}

inline std::string mac(std::string_view key, std::string_view message) {
    unsigned char bytes[SHA256_DIGEST_LENGTH];
    if (!HMAC(EVP_sha256(), key.data(), int(key.size()),
              reinterpret_cast<const unsigned char*>(message.data()), message.size(), bytes, nullptr))
        return {};
    return {reinterpret_cast<const char*>(bytes), sizeof(bytes)};
}

inline bool allowed(std::string_view path) {
    if (path == "graphics.json") return true;
    const bool profile = path.starts_with("graphics/") && path.ends_with(".json");
    if (path.empty() || path.size() > 512 ||
        path.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-./ ") != path.npos)
        return false;
    for (;;) {
        auto slash = path.find('/');
        auto part = path.substr(0, slash);
        if (part.empty() || part.front() == '.' || part.front() == ' ' ||
            part.back() == '.' || part.back() == ' ') return false;
        if (slash == path.npos) break;
        path.remove_prefix(slash + 1);
    }
    for (auto suffix : {".ashader", ".mat", ".png", ".jpg", ".jpeg", ".bmp", ".atex", ".obj", ".fbx", ".wav"})
        if (path.ends_with(suffix)) return true;
    return profile;
}
}
