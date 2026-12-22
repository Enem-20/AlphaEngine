#pragma once

#include "AssetPaths.hpp"
#include "AssetPlacement.hpp"
#include "ModelImport.hpp"
#include <Alpha/Engine/Runtime.hpp>
#include <cctype>

namespace Alpha::Engine::Authoring {
struct AssetImport {
    using Path = std::filesystem::path;
    static std::string extension(const Path& file) {
        auto ext = file.extension().string();
        std::ranges::transform(ext, ext.begin(), [](unsigned char c) { return char(std::tolower(c)); });
        return ext;
    }
    static bool model(const Path& file) {
        auto ext = extension(file);
        return ext == ".obj" || ext == ".fbx" || ext == ".amesh";
    }
    static Result<std::string> importImage(Runtime& runtime, const Path& file, const Path& assets, const Path& build) {
        namespace fs = std::filesystem;
        std::error_code ec;
        auto src = fs::canonical(file, ec);
        if (ec || !ModelImport::image(src) || !fs::is_regular_file(src,ec) || ec ||
            fs::file_size(src,ec) > (64u<<20) || ec) return fail("Expected an image up to 64 MiB");
        auto local = src.lexically_relative(assets);
        if (local.empty() || *local.begin()=="..")
            local = Path("textures") / src.filename().replace_extension(extension(src));
        auto key = local.generic_string();
        auto bytes = readDocumentFile(src);
        if (!bytes) return fail(bytes.error());
        AssetPlacement placement(assets,build);
        if (auto result = placement.add(key,std::move(*bytes)); !result) return fail(result.error());
        auto invalidate = [&](const auto& path) { return runtime.invalidateResource(path); };
        auto status = placement.install(invalidate,[&](const auto& path) -> Status {
            auto image = runtime.resources().load<Texture>(path);
            if (!image) return fail(image.error());
            return {};
        });
        if (!status) return fail(status.error());
        return key;
    }
    static Result<ModelImport> import(Runtime& runtime, const Path& file, const Path& assets,
                                      const Path& build) {
        namespace fs = std::filesystem;
        std::error_code ec;
        auto src = fs::canonical(file, ec);
        auto ext = extension(src);
        if (ec || !fs::is_regular_file(src, ec) || ec || (!model(src) && ext != ".mtl" && ext != ".mat"))
            return fail("Expected an OBJ, FBX, MTL or material file");
        if (fs::file_size(src, ec) > (256u << 20) || ec) return fail("Cannot import model over 256 MiB");
        auto local = src.lexically_relative(assets);
        auto allowed = [&](std::string key) {
            if (ext == ".mat") return !key.empty() && materialPath(key);
            if (ext == ".mtl") key = Path(key).replace_extension(".obj").generic_string();
            return modelPath(key);
        };
        if (!allowed(local.generic_string()))
            local = Path(ext == ".mat" ? "materials" : "models") / src.filename().replace_extension(ext);
        auto key = local.generic_string();
        if (!allowed(key)) return fail("Invalid or too long asset path");
        auto bytes = readDocumentFile(src);
        if (!bytes) return fail(bytes.error());
        auto imported = ModelImport::decode(src, key, *bytes);
        if (!imported) return fail(imported.error());
        AssetPlacement placement(assets, build);
        if (auto status = placement.add(key, std::move(*bytes)); !status) return fail(status.error());
        for (auto& output : imported->files)
            if (auto status = placement.add(output.path, std::move(output.data), output.editable); !status)
                return fail(status.error());
        const bool split = imported->parts.size() > 1 && std::ranges::all_of(imported->parts, [](const auto& part) {
            return part.mesh.ends_with(".amesh");
        });
        auto validate = [&](const std::string& path) -> Status {
            if (path.ends_with(".mat")) {
                auto paint = runtime.resources().load<Material>(path);
                if (!paint) return fail(paint.error());
            } else if (ModelImport::image(path)) {
                auto texture = runtime.resources().load<Texture>(path);
                if (!texture) return fail(texture.error());
            } else if (path == key && model(path) && !split) {
                auto mesh = runtime.resources().load<Model>(path);
                if (!mesh) return fail(mesh.error());
            }
            return {};
        };
        auto invalidate = [&](const std::string& path) { return runtime.invalidateResource(path); };
        if (auto result = placement.install(invalidate, validate); !result) return fail(result.error());
        imported->files.clear();
        return imported;
    }
};
}
