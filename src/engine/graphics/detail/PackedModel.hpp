#pragma once

#include <Alpha/Engine/Asset.hpp>
#include <Alpha/Engine/GameAssets.hpp>
#if __has_include(<Alpha/Engine/GameMaterials.hpp>)
#include <Alpha/Engine/GameMaterials.hpp>
#endif

namespace Alpha::Engine::detail {

template<class Backend, class State>
Result<Asset<Model>> loadPackedModel(State& state, const char* key) {
#if __has_include(<Alpha/Engine/GameMaterials.hpp>)
    return GameMaterials::resolveModel(key, [&]<unsigned Vertices, unsigned Indices>(const char* path) -> Result<Asset<Model>> {
        static_assert(Vertices > 0 && Indices > 0 && !(Indices % 3) && sizeof(ModelVertex) == 32);
        struct Storage {
            Model model;
            ModelVertex vertices[Vertices];
            std::uint32_t indices[Indices];
        };
        GameAssets archive;
        if (auto status = archive.open(); !status) return fail(status.error());
        auto file = archive.stream(path);
        if (!file) return fail(file.error());
        auto read = [&](auto& data) {
            auto bytes = file->read(data, sizeof(data));
            return bytes && *bytes == sizeof(data);
        };
        std::uint32_t header[3];
        if (file->size() != sizeof(header) + sizeof(Storage::vertices) + sizeof(Storage::indices) ||
            !read(header) || header[0] != 0x314f4d41 || header[1] != Vertices || header[2] != Indices)
            return fail("Invalid packed model header");
        bool valid = false;
        auto asset = Backend::template capture<Model, Storage>(state, [&](Storage& storage) {
            valid = read(storage.vertices) && read(storage.indices);
            if (valid) for (auto i : storage.indices) {
                if (i >= Vertices) {
                    valid = false;
                    break;
                }
            }
            storage.model = {{storage.vertices, Vertices}, {storage.indices, Indices}};
            return &storage.model;
        });
        if (!asset) return fail(asset.error());
        if (!valid) return fail("Invalid packed model data");
        return asset;
    });
#else
    return fail("No packed model archive");
#endif
}

}
