#pragma once

#include <Alpha/Engine/Authoring/AssetInput.hpp>
#include <ModelBuffer.hpp>
#include <ModelSource.hpp>
#include <algorithm>
#include <filesystem>
#include <map>
#include <optional>

namespace Alpha::Engine::Authoring {
struct ModelImport {
    using Path = std::filesystem::path;
    using Text = std::string_view;
    using Buffer = Alpha::Engine::model_source::Buffer;
    struct Part {
        std::string name, mesh, material;
        std::optional<Buffer> geometry{};
    };
    struct File {
        std::string path, data;
        bool editable{};
    };
    std::string key, warning;
    std::vector<Part> parts;
    std::vector<File> files;
    std::vector<Path> dependencies;
    std::map<std::string, std::string> paints;

    static std::string clean(Text value) {
        std::string name;
        for (unsigned char c : value.substr(0, 28))
            name += (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ? char(c) : '_';
        return name.empty() ? "Model" : name;
    }
    static std::string directory(Text path) {
        std::uint64_t id = 14695981039346656037ull;
        for (unsigned char c : path) id = (id ^ c) * 1099511628211ull;
        return clean(Path(path).stem().string()).substr(0, 15) + "_" + std::to_string(id);
    }
    static std::string relative(Text value) {
        std::string name(value);
        std::replace(name.begin(), name.end(), '\\', '/');
        if (name.empty() || name.front() == '/' || name.find("..") != name.npos ||
            name.find(':') != name.npos || name.find('\0') != name.npos) return {};
        return Path(name).lexically_normal().generic_string();
    }
    static std::string library(Text input) {
        while (!input.empty()) {
            auto end = input.find_first_of("\r\n");
            auto line = input.substr(0, end);
            input.remove_prefix(end == Text::npos ? input.size() : end + 1);
            auto pos = line.find_first_not_of(" \t");
            if (pos == Text::npos) continue;
            line.remove_prefix(pos);
            if (!line.starts_with("mtllib ") && !line.starts_with("mtllib\t")) continue;
            line.remove_prefix(7);
            while (!line.empty() && (line.front() == ' ' || line.front() == '\t')) line.remove_prefix(1);
            while (!line.empty() && (line.back() == ' ' || line.back() == '\t')) line.remove_suffix(1);
            if (line.size() >= 2 && line.front() == '"' && line.back() == '"') line = line.substr(1, line.size()-2);
            return relative(line);
        }
        return {};
    }
    std::string adjacent(const Path& root, const std::string& name, std::size_t limit) {
        namespace fs = std::filesystem;
        // Empty source paths denote self-contained snapshots (e.g. a VCS
        // revision). Never resolve their dependencies against the live tree.
        if (root.empty() || name.empty()) return {};
        dependencies.push_back(root/name);
        std::error_code ec;
        auto path = fs::canonical(root / name, ec);
        if (ec || !fs::is_regular_file(path, ec) || ec || fs::file_size(path, ec) > limit || ec ||
            path.lexically_relative(root).generic_string().starts_with("..")) return {};
        auto data = assetBytes(path,limit);
        return data ? std::move(*data) : std::string{};
    }

    static bool image(const Path& source) {
        auto ext = source.extension().string();
        for (auto& c : ext) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
        return ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".bmp";
    }
    std::string material(const ufbx_material& mat, const Path& folder, const std::string& base) {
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
            auto path = relative({file.data, file.length});
            std::string bytes;
            if (texture->content.size && texture->content.size <= (64u << 20))
                bytes.assign(static_cast<const char*>(texture->content.data), texture->content.size);
            else if (image(path))
                bytes = adjacent(folder, path, 64u << 20);
            if (auto ext=imageExtension(bytes); !ext.empty()) {
                auto key = "textures/" + base + std::string(ext);
                files.push_back({key, std::move(bytes)});
                result += ",\n  \"texture\": \"" + key + "\"";
            } else warning = "Missing or unsupported base texture, using material color";
        }
        return result + "\n}\n";
    }

    Alpha::Engine::Status importLibrary(const Path& folder, Text libraryKey, Text contents) {
        using namespace Alpha::Engine;
        auto input = model_source::open(std::as_bytes(std::span(contents)), UFBX_FILE_FORMAT_MTL, {}, true);
        if (!input) return fail(input.error());
        if (!input->scene->materials.count || input->scene->materials.count > 1024)
            return fail("Invalid material library size");
        auto prefix = directory(libraryKey) + "/";
        for (auto* mat : input->scene->materials) {
            std::string name(mat->name.data, mat->name.length);
            auto base = prefix + std::to_string(mat->typed_id) + "_" + clean(name);
            auto path = "materials/" + base + ".mat";
            auto value = material(*mat, folder, base);
            files.push_back({path, std::move(value), true});
            paints[name] = path;
        }
        return {};
    }

    static Alpha::Engine::Result<ModelImport> read(const Path& source, std::string key, bool preview = false,
                                                    Buffer* unsplit = nullptr) {
        auto bytes = assetBytes(source,256u << 20);
        if (!bytes) return Alpha::Engine::fail(bytes.error());
        return decode(source, std::move(key), *bytes, preview, unsplit);
    }
    static Alpha::Engine::Result<ModelImport> decode(const Path& source, std::string key, Text bytes,
                                                      bool preview = false, Buffer* unsplit = nullptr) {
        using namespace Alpha::Engine;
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
                    auto value = out.material(*mat, folder, base);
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
};
}
