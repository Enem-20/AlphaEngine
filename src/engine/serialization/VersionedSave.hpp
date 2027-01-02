#pragma once
#include <Alpha/Engine/SaveFile.hpp>

namespace Alpha::Engine {
// Register only known layouts. Never retry a malformed payload with a different
// reader once a header matches. Assign unique static type names across releases.
template<class T, unsigned Depth = 0>
[[nodiscard]] Result<T> deserializeVersioned(std::string_view bytes) {
    static_assert(Depth < 32, "Cycle or excessive number of save revisions");
    if (bytes.starts_with(binary::archiveHeader<T>())) return deserialize<T>(bytes);
    if constexpr (binary::ComponentUpgrade<T>) {
        using Previous = typename T::Previous;
        auto value = deserializeVersioned<Previous, Depth+1>(bytes);
        if (!value) return fail(value.error());
        return T::upgrade(*value);
    } else return fail("Unknown archive layout");
}

template<class T>
[[nodiscard]] Result<T> loadVersionedSave(const std::filesystem::path& path) {
    auto data = readSaveFile(path);
    if (!data) return fail(data.error());
    return deserializeVersioned<T>(*data);
}

[[nodiscard]] ALPHA_API Status createSaveFile(const std::filesystem::path& path, std::string_view payload);
}
