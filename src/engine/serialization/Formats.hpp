#pragma once

#include <Alpha/Engine/Document.hpp>
#include <Alpha/Engine/Export.hpp>
#include <filesystem>
#include <functional>
#include <memory>

namespace Alpha::Engine {

struct Format {
    std::function<Result<std::string>(const Value&)> encode;
    std::function<Result<Value>(std::string_view)> decode;
};

[[nodiscard]] ALPHA_API Status registerFormat(std::string_view extension, Format format);
[[nodiscard]] ALPHA_API Status unregisterFormat(std::string_view extension);
[[nodiscard]] ALPHA_API Result<std::string> fileFormat(const std::filesystem::path& path);
[[nodiscard]] ALPHA_API Result<std::string> encodeDocument(const Value& value, std::string_view format);
[[nodiscard]] ALPHA_API Result<Value> decodeDocument(std::string_view bytes, std::string_view format);

template<class Codec> Format makeFormat(Codec codec) {
    auto shared = std::make_shared<const Codec>(std::move(codec));
    return {
        [shared](const Value& value) {
            return shared->serialize(value);
        },
        [shared](std::string_view bytes) {
            return shared->parse(bytes);
        }
    };
}

template<class T> [[nodiscard]] Result<std::string> serialize(const T& value, std::string_view format) {
    if (format.empty() || format == "asav") return serialize(value);
    auto document = toValue(value);
    if (!document) return std::unexpected(std::move(document).error());
    return encodeDocument(*document, format);
}

template<class T> [[nodiscard]] Result<T> deserialize(std::string_view bytes, std::string_view format) {
    if (format.empty() || format == "asav") return deserialize<T>(bytes);
    auto document = decodeDocument(bytes, format);
    if (!document) return std::unexpected(std::move(document).error());
    return fromValue<T>(*document);
}

template<class T> [[nodiscard]] Result<std::shared_ptr<T>> deserializeShared(
        std::string_view bytes, std::string_view format) {
    if (format.empty() || format == "asav") return deserializeShared<T>(bytes);
    auto document = decodeDocument(bytes, format);
    if (!document) return std::unexpected(std::move(document).error());
    return fromValueShared<T>(*document);
}

}
