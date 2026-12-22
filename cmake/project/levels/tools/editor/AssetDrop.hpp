#pragma once

#include "Project.hpp"
#include "AssetPlacement.hpp"
#include "ModelImport.hpp"
#include "Surface.hpp"
#include <filesystem>

namespace Editor {
class AssetDrop {
    using Path = std::filesystem::path;
    Path held_;
    float x_{}, y_{};

  public:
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
    static int add(Document& doc, const ModelImport& imported, Vec3 position) {
        auto name = Path(imported.key).stem().string();
        if (name.empty() || name.size() > 31) name = "Model";
        auto coord = [](float v) { return int(std::round(std::clamp(v * 100.f, -100000.f, 100000.f))); };
        doc.store("Add model " + name);
        int root = -1;
        for (const auto& part : imported.parts) {
            Object obj{root < 0 ? name : part.name, "Model", coord(position.x), coord(position.y),
                       100, 100, "#ffffff", coord(position.z)};
            obj.model = part.mesh;
            obj.material = part.material;
            int index = doc.edit.scene().append(std::move(obj), root);
            if (root < 0) root = index;
        }
        return root;
    }
    static Status check(const Path& folder) {
        auto key = folder / "sample.obj";
        if (auto status = writeDocumentFile(folder / "sample.mtl",
                "newmtl Blue\nKd 0.2 0.4 0.9\nnewmtl Red\nKd 1 0 0\nd 0.5\n"); !status) return status;
        if (auto status = writeDocumentFile(key,
                "mtllib sample.mtl\nv 0 0 0\nv 1 0 0\nv 1 1 0\nv 0 1 0\nusemtl Blue\nf 1 2 3\nusemtl Red\nf 1 3 4\n"); !status)
            return status;
        auto imported = ModelImport::read(key, "models/sample.obj");
        if (!imported) return fail(imported.error());
        if (imported->parts.size() != 2 || imported->paints.size() != 2 ||
            imported->parts[0].material == imported->parts[1].material) return fail("Model material grouping failed");
        Document doc(folder / "scene.json");
        add(doc, *imported, {});
        const auto& objects = doc.edit.scene().objects;
        if (objects.size() != 2 || objects[1].parent != objects[0].id ||
            !modelPath(objects[0].model) || !modelPath(objects[1].model)) return fail("Model hierarchy import failed");
        doc.undo();
        if (!doc.edit.scene().objects.empty()) return fail("Model import should undo in one step");
        return {};
    }
    void begin(const Path& path, float x, float y) {
        held_ = path;
        x_ = x;
        y_ = y;
    }
    void update(Surface& ui, Box scene, auto&& drop) {
        if (held_.empty()) return;
        bool moved = std::abs(ui.mouse.x - x_) > 4 || std::abs(ui.mouse.y - y_) > 4;
        if (moved && ui.mouse.down) {
            int x = int(ui.mouse.x) + 10, y = int(ui.mouse.y) + 8;
            ui.fill({x, y, 184, 24}, 0x325c87);
            ui.text({x + 5, y, 175, 24}, held_.filename().string());
        }
        if (!ui.mouse.down) {
            auto path = std::exchange(held_, {});
            if (moved && ui.mouse.released && ui.hover(scene)) drop(path);
        }
    }
};
}
