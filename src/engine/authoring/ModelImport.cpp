#include <Alpha/Engine/Authoring/ModelImport.hpp>
#include <ModelSource.hpp>

namespace Alpha::Engine::Authoring {
static std::string material(ModelImport& out, const ufbx_material& mat,
                            const ModelImport::Path& folder, const std::string& base) {
    const auto& map = mat.pbr.base_color;
    auto color = map.has_value ? map.value_vec3 : ufbx_vec3{1,1,1};
    auto channel = [](double x) { return std::to_string(std::isfinite(x) ? std::clamp(x,0.,1.) : 1.); };
    const auto& opacity = mat.pbr.opacity;
    std::string result = "{\n  \"r\": " + channel(color.x) + ",\n  \"g\": " + channel(color.y) +
                         ",\n  \"b\": " + channel(color.z) + ",\n  \"a\": " +
                         channel(opacity.has_value ? opacity.value_real : 1.);
    if (opacity.has_value && opacity.value_real < 1.) result += ",\n  \"blend\": \"alpha\"";
    if (const auto* texture = map.texture ? map.texture : mat.fbx.diffuse_color.texture) {
        auto file = texture->relative_filename;
        if (!file.length) file = texture->filename;
        auto path = ModelImport::relative({file.data, file.length});
        std::string bytes;
        if (texture->content.size && texture->content.size <= (64u << 20))
            bytes.assign(static_cast<const char*>(texture->content.data), texture->content.size);
        else if (ModelImport::image(path))
            bytes = out.adjacent(folder, path, 64u << 20);
        if (auto ext=imageExtension(bytes); !ext.empty()) {
            auto key = "textures/" + base + std::string(ext);
            out.files.push_back({key, std::move(bytes)});
            result += ",\n  \"texture\": \"" + key + "\"";
        } else out.warning = "Missing or unsupported base texture, using material color";
    }
    return result + "\n}\n";
}

Status ModelImport::importLibrary(const Path& folder, Text libraryKey, Text contents) {
    auto input = model_source::open(std::as_bytes(std::span(contents)), UFBX_FILE_FORMAT_MTL, {}, true);
    if (!input) return fail(input.error());
    if (!input->scene->materials.count || input->scene->materials.count > 1024)
        return fail("Invalid material library size");
    auto prefix = directory(libraryKey) + "/";
    for (auto* mat : input->scene->materials) {
        std::string name(mat->name.data, mat->name.length);
        auto base = prefix + std::to_string(mat->typed_id) + "_" + clean(name);
        auto path = "materials/" + base + ".mat";
        auto value = material(*this, *mat, folder, base);
        files.push_back({path, std::move(value), true});
        paints[name] = path;
    }
    return {};
}

Result<ModelImport> ModelImport::read(const Path& source, std::string key, bool preview,
                                                Buffer* unsplit) {
    auto bytes = assetBytes(source,256u << 20);
    if (!bytes) return Alpha::Engine::fail(bytes.error());
    return decode(source, std::move(key), *bytes, preview, unsplit);
}
Result<ModelImport> ModelImport::decode(const Path& source, std::string key, Text bytes,
                                                  bool preview, Buffer* unsplit) {
    ModelImport out;
    out.key = key;
    auto data = std::as_bytes(std::span(bytes));
    auto single = [&] {
        out.parts.push_back({clean(Path(key).stem().string()), key, {}});
        return std::move(out);
    };
    if (key.ends_with(".amesh")) {
        auto layout = model_source::validate(data);
        if (!layout) return fail(layout.error());
        auto result = single();
        if (preview) {
            auto& mesh = result.parts.front().geometry.emplace();
            mesh.vertices.resize(layout->vertices);
            mesh.indices.resize(layout->indices);
            auto size = layout->vertices*sizeof(ModelVertex);
            std::memcpy(mesh.points(),data.data()+12,size);
            std::memcpy(mesh.elements(),data.data()+12+size,layout->indices*sizeof(std::uint32_t));
        }
        return result;
    }
    if (key.ends_with(".mtl")) {
        if (auto status = out.importLibrary(source.parent_path(), key, bytes); !status)
            return fail(status.error());
        return out;
    }
    if (key.ends_with(".mat")) return out;
    auto format = key.ends_with(".fbx") ? UFBX_FILE_FORMAT_FBX : UFBX_FILE_FORMAT_OBJ;
    auto folder = source.parent_path();
    std::string mtl;
    if (format == UFBX_FILE_FORMAT_OBJ) {
        auto name = library(bytes);
        if (name.empty() && !preview) return single();
        mtl = out.adjacent(folder, name, 8u << 20);
        if (mtl.empty() && !preview) {
            out.warning = "Missing MTL, using default material";
            return single();
        }
        if (!mtl.empty() && !Text(name).ends_with(".mtl") && !Text(name).ends_with(".MTL")) return fail("Expected an MTL library");
        if (!mtl.empty()) {
            auto libraryKey = (Path(key).parent_path() / name).generic_string();
            if (!preview) out.files.push_back({libraryKey, mtl, true});
            folder = (folder / name).parent_path();
            if (auto status = out.importLibrary(folder, libraryKey, mtl); !status) return fail(status.error());
        } else if (!name.empty()) out.warning = "Missing MTL, using default material";
    }
    auto input = model_source::open(data, format, mtl, true);
    if (!input) return fail(input.error());
    if (!preview && input->scene->materials.count == 0) return single();
    if (input->scene->materials.count > 1024) return fail("Too many model materials");
    Buffer combined(input->capacity);
    std::vector<std::vector<unsigned>> groups(input->scene->materials.count + 1);
    auto size = model_source::extract(*input, combined, [&](const ufbx_material* mat, std::size_t first, std::size_t n) {
        auto& group = groups[mat ? mat->typed_id : groups.size()-1];
        for (std::size_t i = first; i < first + n; ++i) group.push_back(unsigned(i));
    });
    if (!size) return fail(size.error());
    auto count = std::ranges::count_if(groups, [](const auto& g) { return !g.empty(); });
    const auto prefix = directory(key) + "/";
    std::vector<unsigned> remap(count > 1 ? size->vertices : 0, ~0u);
    for (std::size_t k = 0; k < groups.size(); ++k) {
        const auto& indices = groups[k];
        if (indices.empty()) continue;
        const auto* mat = k < input->scene->materials.count ? input->scene->materials.data[k] : nullptr;
        auto name = mat ? clean({mat->name.data, mat->name.length}) : "Default";
        auto base = prefix + std::to_string(k) + "_" + name;
        Part part{name, key, {}};
        if (mat) {
            auto paint = out.paints.find(std::string(mat->name.data, mat->name.length));
            if (paint != out.paints.end()) part.material = paint->second;
            else {
                part.material = "materials/" + base + ".mat";
                auto value = material(out, *mat, folder, base);
                out.files.push_back({part.material, std::move(value), true});
            }
        }
        if (count > 1) {
            Buffer mesh;
            mesh.indices.reserve(indices.size());
            for (auto corner : indices) {
                const auto index = combined.indices[corner];
                auto& target = remap[index];
                if (target == ~0u) {
                    target = unsigned(mesh.vertices.size());
                    mesh.vertices.push_back(combined.vertices[index]);
                }
                mesh.indices.push_back(target);
            }
            for (auto corner : indices) remap[combined.indices[corner]] = ~0u;
            part.mesh = "models/" + base + ".amesh";
            if (preview) part.geometry.emplace(std::move(mesh));
            else {
                auto encoded = mesh.encode();
                if (auto valid = model_source::validate(std::as_bytes(std::span(encoded))); !valid)
                    return fail(valid.error());
                out.files.push_back({part.mesh, std::move(encoded)});
            }
        } else if (preview) {
            combined.vertices.resize(size->vertices);
            combined.indices.resize(size->indices);
            part.geometry.emplace(std::move(combined));
        }
        out.parts.push_back(std::move(part));
    }
    if (out.parts.empty()) return fail("No model parts");
    // Raw OBJ/FBX paths remain addressable alongside the material parts.
    // Hand the original geometry to the cooker without importing it twice.
    if (unsplit && count > 1) {
        combined.vertices.resize(size->vertices);
        combined.indices.resize(size->indices);
        *unsplit = std::move(combined);
    }
    auto main = std::ranges::max_element(groups, {}, [](const auto& group) { return group.size(); });
    auto root = std::count_if(groups.begin(), main, [](const auto& group) { return !group.empty(); });
    std::swap(out.parts.front(), out.parts[root]);
    return out;
}
}
