#pragma once

#include "PersistentState.hpp"
#include <Alpha/Contracts/Result.hpp>
#include <Alpha/Engine/Serialization.hpp>
#include <Alpha/Json/Json.hpp>
#include <charconv>

namespace Alpha::Engine::LuaData {

inline Result<bool> plainValue(binary::Reader& in, Json::Value& value) {
    auto tag = in.take(1);
    if (!tag) return std::unexpected(std::move(tag).error());
    switch (tag->front()) {
    case 'T': value = true; break;
    case 'F': value = false; break;
    case 'N': {
        double n;
        if (auto status = in.number(n); !status) return std::unexpected(std::move(status).error());
        value = n;
        break;
    }
    case 'S': {
        auto status = binary::transfer(in, value.data.emplace<std::string>());
        if (!status) return std::unexpected(std::move(status).error());
        break;
    }
    case '{': {
        auto& table = value.data.emplace<Json::Object>();
        for (;;) {
            auto keyType = in.take(1);
            if (!keyType) return std::unexpected(std::move(keyType).error());
            if (*keyType == "}") break;
            if (*keyType != "S") return false;
            std::string key;
            if (auto status = binary::transfer(in, key); !status)
                return std::unexpected(std::move(status).error());
            auto plain = plainValue(in, table[std::move(key)]);
            if (!plain || !*plain) return plain;
        }
        break;
    }
    default: return false;
    }
    return true;
}

inline Result<std::string> toDocument(std::string_view bytes) {
    binary::Reader in{bytes};
    Json::Value root;
    const Json::Codec codec;
    auto header = in.take(signature.size());
    if (!header) return std::unexpected(std::move(header).error());
    if (*header != signature) return fail("Invalid Lua state");
    auto plain = plainValue(in, root);
    if (!plain) return std::unexpected(std::move(plain).error());
    if (*plain && !root.find("$luaBytes")) {
        if (auto text = codec.serialize(root)) return std::move(*text);
    }

    constexpr char digits[] = "0123456789abcdef";
    std::string hex;
    hex.reserve(bytes.size() * 2);
    for (char byte : bytes) {
        const auto n = static_cast<unsigned char>(byte);
        hex += digits[n >> 4];
        hex += digits[n & 15];
    }
    Json::Object envelope;
    envelope.emplace("$luaBytes", std::move(hex));
    return codec.serialize(std::move(envelope));
}

inline Status writePlain(binary::Writer& out, const Json::Value& value) {
    if (const auto* table = value.getIf<Json::Object>()) {
        if (auto status = out.append("{"); !status) return status;
        for (const auto& [key, child] : *table) {
            if (auto status = out.append("S"); !status) return status;
            if (auto status = binary::transfer(out, key); !status) return status;
            if (auto status = writePlain(out, child); !status) return status;
        }
        if (auto status = out.append("}"); !status) return status;
    } else if (const auto* text = value.getIf<std::string>()) {
        if (auto status = out.append("S"); !status) return status;
        if (auto status = binary::transfer(out, *text); !status) return status;
    } else if (const auto* flag = value.getIf<bool>()) {
        if (auto status = out.append(*flag ? "T" : "F"); !status) return status;
    } else if (const auto* number = value.getIf<double>()) {
        if (auto status = out.append("N"); !status) return status;
        if (auto status = out.number(*number); !status) return status;
    } else if (const auto* n = value.getIf<std::int64_t>(); n && *n >= -(1LL << 53) && *n <= (1LL << 53)) {
        if (auto status = out.append("N"); !status) return status;
        if (auto status = out.number(static_cast<double>(*n)); !status) return status;
    } else {
        return fail("Unsupported value or imprecise integer in self.state");
    }
    if (out.bytes.size() > maxBytes) return fail("Lua state is too large");
    return {};
}

inline Result<std::string> fromDocument(std::string_view text) {
    if (text.size() > maxBytes * 6) return fail("Lua document is too large");
    auto root = Json::Codec{}.parse(text);
    if (!root) return std::unexpected(std::move(root).error());
    const auto* table = root->getIf<Json::Object>();
    if (!table) return fail("Expected self.state object");
    if (const auto* encoded = root->find("$luaBytes")) {
        const auto* hex = encoded->getIf<std::string>();
        if (table->size() != 1 || !hex || hex->size() % 2 || hex->size() > maxBytes * 2)
            return fail("Invalid Lua state envelope");
        std::string bytes(hex->size() / 2, '\0');
        const char* p = hex->data();
        for (char& byte : bytes) {
            unsigned n{};
            const auto [end, error] = std::from_chars(p, p + 2, n, 16);
            if (error != std::errc{} || end != p + 2) return fail("Invalid Lua state hex");
            byte = static_cast<char>(n);
            p = end;
        }
        return bytes;
    }
    binary::Writer out;
    if (auto status = out.append(signature); !status) return std::unexpected(std::move(status).error());
    if (auto status = writePlain(out, *root); !status) return std::unexpected(std::move(status).error());
    return std::move(out.bytes);
}

}
