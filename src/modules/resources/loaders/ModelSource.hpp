#pragma once
#include <Alpha/Contracts/ModelVertex.hpp>
#include <Alpha/Contracts/Result.hpp>
#include <ufbx.h>
#include <cmath>
#include <charconv>
#include <cstdint>
#include <limits>
#include <memory>
#include <span>
#include <string_view>

namespace Alpha::Engine::model_source {
constexpr std::size_t budget = 128u << 20;
constexpr auto maxCorners = budget / (sizeof(ModelVertex) + sizeof(std::uint32_t));
static_assert(std::is_trivially_copyable_v<ModelVertex> && sizeof(ModelVertex) == 8 * sizeof(float));

inline Status appendMesh(const ufbx_mesh& mesh, auto& output, std::size_t& count, auto&& part) {
    if (!mesh.num_triangles || !mesh.instances.count) return {};
    if (!mesh.vertex_position.exists || !mesh.vertex_normal.exists)
        return fail("Missing model positions or normals");

    auto* elements = output.elements();
    std::size_t corners = 0;
    for (std::size_t i = 0; i < mesh.faces.count; ++i) {
        const auto face = mesh.faces.data[i];
        if (face.num_indices < 3 || (mesh.face_hole.count && mesh.face_hole.data[i])) continue;
        const auto triangles = ufbx_triangulate_face(elements + corners,
            mesh.num_triangles * 3 - corners, &mesh, face);
        if (triangles != face.num_indices - 2) return fail("Cannot triangulate model face");
        corners += triangles * 3;
    }

    for (const auto* node : mesh.instances) {
        const auto& world = node->geometry_to_world;
        const auto normalMatrix = ufbx_matrix_for_normals(&world);
        auto* vertices = output.points() + count;
        for (std::size_t i = 0; i < corners; ++i) {
            const auto index = elements[i];
            const auto p = ufbx_transform_position(&world, ufbx_get_vertex_vec3(&mesh.vertex_position, index));
            const auto n = ufbx_vec3_normalize(ufbx_transform_direction(
                &normalMatrix, ufbx_get_vertex_vec3(&mesh.vertex_normal, index)));
            const auto uv = mesh.vertex_uv.exists ? ufbx_get_vertex_vec2(&mesh.vertex_uv, index) : ufbx_vec2{};
            for (auto value : {p.x, p.y, p.z, n.x, n.y, n.z, uv.x, uv.y}) {
                if (!(std::abs(value) <= std::numeric_limits<float>::max()))
                    return fail("Invalid model vertex");
            }
            vertices[i] = {float(p.x), float(p.y), float(p.z), float(n.x), float(n.y), float(n.z),
                           float(uv.x), float(uv.y)};
        }
        if (ufbx_matrix_determinant(&world) < 0) {
            for (std::size_t i = 0; i < corners; i += 3) std::swap(vertices[i + 1], vertices[i + 2]);
        }
        if constexpr (!std::is_same_v<std::remove_cvref_t<decltype(part)>, std::nullptr_t>) {
            std::size_t offset = count;
            for (std::size_t i = 0; i < mesh.faces.count; ++i) {
                auto face = mesh.faces.data[i];
                if (face.num_indices < 3 || (mesh.face_hole.count && mesh.face_hole.data[i])) continue;
                auto slot = mesh.face_material.count ? mesh.face_material.data[i] : 0;
                const auto* material = slot < node->materials.count ? node->materials.data[slot] : nullptr;
                const auto size = std::size_t(face.num_indices - 2) * 3;
                part(material, offset, size);
                offset += size;
            }
        }
        count += corners;
    }
    return {};
}

inline bool invalidFaces(std::span<const std::byte> bytes) {
    std::string_view text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    if (text.starts_with("\xef\xbb\xbf")) text.remove_prefix(3);
    int attributes[3]{};
    while (!text.empty()) {
        const auto end = text.find_first_of("\r\n");
        auto line = text.substr(0, end);
        text.remove_prefix(end == text.npos ? text.size() : end + 1);
        line = line.substr(0, line.find('#'));
        auto token = [&]() {
            const auto start = line.find_first_not_of(" \t");
            if (start == line.npos) return std::string_view{};
            line.remove_prefix(start);
            auto word = line.substr(0, line.find_first_of(" \t"));
            line.remove_prefix(word.size());
            return word;
        };
        auto kind = token();
        if (kind == "v") ++attributes[0];
        if (kind == "vt") ++attributes[1];
        if (kind == "vn") ++attributes[2];
        if (kind != "f") continue;
        int count = 0;
        for (auto corner = token(); !corner.empty(); corner = token()) {
            ++count;
            for (int field = 0;; ++field) {
                if (field == 3) return true;
                auto end = corner.find('/');
                auto value = corner.substr(0, end);
                if (value.empty() && field == 0) return true;
                if (!value.empty()) {
                    int index{};
                    auto parsed = std::from_chars(value.data(), value.data() + value.size(), index);
                    if (parsed.ec != std::errc{} || parsed.ptr != value.data() + value.size() ||
                        index == 0 || index > attributes[field] || index < -attributes[field]) return true;
                }
                if (end == corner.npos) break;
                corner.remove_prefix(end + 1);
            }
        }
        if (count < 3) return true;
    }
    return false;
}

struct Source {
    std::unique_ptr<ufbx_scene, decltype(&ufbx_free_scene)> scene;
    std::size_t capacity;
};

inline Result<Source> open(std::span<const std::byte> bytes, ufbx_file_format format,
                           std::string_view mtl = {}, bool materials = false) {
    if (bytes.empty() || bytes.size() > 2 * budget) return fail("Invalid model file size");
    ufbx_load_opts opts{};
    opts.file_format = format;
    opts.temp_allocator.memory_limit = opts.result_allocator.memory_limit = budget;
    opts.node_depth_limit = 256;
    opts.strict = true;
    opts.index_error_handling = UFBX_INDEX_ERROR_HANDLING_ABORT_LOADING;
    opts.generate_missing_normals = true;
    opts.ignore_animation = true;
    opts.ignore_embedded = !materials;
    if (!mtl.empty()) opts.obj_mtl_data = {mtl.data(), mtl.size()};
    opts.skip_skin_vertices = opts.skip_mesh_parts = true;
    opts.load_external_files = false;
    opts.open_file_cb.fn = [](void*, ufbx_stream*, const char*, std::size_t, const ufbx_open_file_info*) {
        return false;
    };
    ufbx_error error{};
    std::unique_ptr<ufbx_scene, decltype(&ufbx_free_scene)> scene{
        ufbx_load_memory(bytes.data(), bytes.size(), &opts, &error), ufbx_free_scene};
    if (!scene && format == UFBX_FILE_FORMAT_OBJ && error.type == UFBX_ERROR_BAD_INDEX && !invalidFaces(bytes)) {
        opts.index_error_handling = UFBX_INDEX_ERROR_HANDLING_NO_INDEX;
        scene.reset(ufbx_load_memory(bytes.data(), bytes.size(), &opts, &error));
    }
    if (!scene) {
        char message[512]{};
        ufbx_format_error(message, sizeof(message), &error);
        return fail(message);
    }

    if (format == UFBX_FILE_FORMAT_MTL && materials) return Source{std::move(scene), 0};
    std::size_t capacity = 0;
    bool hasShortFaces = false;
    for (const auto* mesh : scene->meshes) {
        hasShortFaces |= mesh->num_point_faces || mesh->num_line_faces || mesh->num_empty_faces;
        const auto instances = mesh->instances.count;
        if (instances && mesh->num_triangles > (maxCorners - capacity) / 3 / instances)
            return fail("Model exceeds the geometry size limit");
        capacity += mesh->num_triangles * 3 * instances;
    }
    if (format == UFBX_FILE_FORMAT_OBJ)
        if (hasShortFaces && invalidFaces(bytes)) return fail("Incomplete OBJ polygon: expected at least three vertices");
    if (!capacity) return fail("No triangles in model");
    return Source{std::move(scene), capacity};
}

struct Size { std::size_t vertices, indices; };

inline Result<Size> extract(Source& data, auto& model, auto&& part) {
    std::size_t count = 0;
    for (const auto* mesh : data.scene->meshes) {
        if (auto status = appendMesh(*mesh, model, count, part); !status)
            return std::unexpected(std::move(status).error());
    }

    if (!count) return fail("No visible triangles in model");

    ufbx_error error{};
    ufbx_allocator_opts scratch{};
    scratch.memory_limit = budget;
    ufbx_vertex_stream stream{model.points(), count, sizeof(ModelVertex)};
    const auto unique = ufbx_generate_indices(&stream, 1, model.elements(), count,
                                               &scratch, &error);
    if (!unique) return fail("Cannot generate model indices");
    for (std::size_t i = 0; i < count; i += 3) {
        auto* face = model.elements() + i;
        if (face[0] == face[1] || face[1] == face[2] || face[0] == face[2])
            return fail("Degenerate model triangle");
    }
    return Size{unique, count};
}
}
