#pragma once

#include <Alpha/Engine/Export.hpp>
#include <Alpha/Engine/Serialization.hpp>
#if defined(ALPHA_DOCUMENT_FORMATS) && ALPHA_DOCUMENT_FORMATS
#  include <Alpha/Engine/Formats.hpp>
#endif
#include <filesystem>
#include <string>
#include <string_view>

namespace Alpha::Engine {

[[nodiscard]] ALPHA_API Status writeSaveFile(const std::filesystem::path& path, std::string_view payload);
[[nodiscard]] ALPHA_API Result<std::string> readSaveFile(const std::filesystem::path& path);

[[nodiscard]] ALPHA_API Status createDocumentFile(const std::filesystem::path& path, std::string_view bytes);
[[nodiscard]] ALPHA_API Status writeDocumentFile(const std::filesystem::path& path, std::string_view bytes);
[[nodiscard]] ALPHA_API Result<std::string> readDocumentFile(const std::filesystem::path& path);

namespace detail {
inline Result<std::string> slotFormat(const std::filesystem::path& path) {
#if ALPHA_DOCUMENT_FORMATS
    return fileFormat(path);
#else
    auto ext = path.extension().u8string();
    for (auto& ch : ext) if (ch >= 'A' && ch <= 'Z') ch += 'a' - 'A';
    if (ext == u8".json" || ext == u8".cbor")
        return fail("Document formats unavailable in this build");
    return {};
#endif
}
}

template<class T>
[[nodiscard]] Status saveFile(const std::filesystem::path& path, const T& value) {
    auto format = detail::slotFormat(path);
    if (!format) return std::unexpected(std::move(format).error());
#if ALPHA_DOCUMENT_FORMATS
    if (!format->empty()) {
        auto bytes = serialize(value, *format);
        if (!bytes) return std::unexpected(std::move(bytes).error());
        return writeDocumentFile(path, *bytes);
    }
#endif
    auto bytes = serialize(value);
    if (!bytes) return std::unexpected(std::move(bytes).error());
    return writeSaveFile(path, *bytes);
}

namespace detail {
template<class T, bool stable>
[[nodiscard]] Result<std::conditional_t<stable, std::shared_ptr<T>, T>> readRecord(const std::filesystem::path& path) {
    auto format = slotFormat(path);
    if (!format) return std::unexpected(std::move(format).error());
    auto bytes = format->empty() ? readSaveFile(path) : readDocumentFile(path);
    if (!bytes) return std::unexpected(std::move(bytes).error());
#if ALPHA_DOCUMENT_FORMATS
    if constexpr (stable) return deserializeShared<T>(*bytes, *format);
    else return deserialize<T>(*bytes, *format);
#else
    if constexpr (stable) return deserializeShared<T>(*bytes);
    else return deserialize<T>(*bytes);
#endif
}
}

template<class T> [[nodiscard]] Result<T> loadFile(const std::filesystem::path& path) {
    return detail::readRecord<T, false>(path);
}

template<class T> [[nodiscard]] Result<std::shared_ptr<T>> loadSharedFile(const std::filesystem::path& path) {
    return detail::readRecord<T, true>(path);
}

}
