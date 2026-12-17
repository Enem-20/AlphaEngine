#pragma once

#include <Alpha/Engine/SaveFile.hpp>
#include <ResourceManager.hpp>

template<plain_resource T>
struct ResourceCodec<T> {
    static ResourceResult<std::shared_ptr<T>> snapshot(const T& value)
        requires (Alpha::Engine::binary::shape<T>() == Alpha::Engine::binary::Shape::borrowed) {
        auto bytes = Alpha::Engine::serialize(value);
        if (!bytes) return std::unexpected(std::move(bytes).error());
        return Alpha::Engine::deserializeShared<T>(*bytes);
    }
    static ResourceStatus save(const T& value, const std::filesystem::path& path) {
        return Alpha::Engine::saveFile(path, value);
    }
    static ResourceResult<std::shared_ptr<T>> loadShared(const std::filesystem::path& path) {
        return Alpha::Engine::loadSharedFile<T>(path);
    }
    static ResourceResult<T> load(const std::filesystem::path& path) {
        return Alpha::Engine::loadFile<T>(path);
    }
};
