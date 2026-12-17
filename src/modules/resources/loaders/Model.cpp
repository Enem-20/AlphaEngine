#include <Alpha/Engine/Asset.hpp>
#include <Alpha/Engine/Module.hpp>
#include <ResourceMemory.hpp>
#include <ufbx.h>

#include <cmath>
#include <limits>
#include <memory>
#include <new>
#include <span>

namespace {
using namespace Alpha::Engine;

constexpr std::size_t budget = 128u << 20;
constexpr auto maxCorners = budget / (sizeof(ModelVertex) + sizeof(std::uint32_t));
static_assert(std::is_trivially_copyable_v<ModelVertex> && sizeof(ModelVertex) == 8 * sizeof(float));

struct OwnedModel {
    ResourceBlock vertices;
    ResourceBlock indices;
    Model asset;

    ModelVertex* points() const { return reinterpret_cast<ModelVertex*>(vertices.data()); }
    std::uint32_t* elements() const { return reinterpret_cast<std::uint32_t*>(indices.data()); }
};

Status appendMesh(const ufbx_mesh& mesh, OwnedModel& output, std::size_t& count) {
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
        count += corners;
    }
    return {};
}

template<ufbx_file_format format>
Result<std::unique_ptr<OwnedModel>> decode(std::span<const std::byte> bytes, AssetDecodeContext& context) {
    if (bytes.empty() || bytes.size() > 2 * budget) return fail("Invalid model file size");
    ufbx_load_opts opts{};
    opts.file_format = format;
    opts.temp_allocator.memory_limit = opts.result_allocator.memory_limit = budget;
    opts.node_depth_limit = 256;
    opts.strict = true;
    opts.index_error_handling = UFBX_INDEX_ERROR_HANDLING_ABORT_LOADING;
    opts.generate_missing_normals = true;
    opts.ignore_animation = opts.ignore_embedded = true;
    opts.skip_skin_vertices = opts.skip_mesh_parts = true;
    opts.load_external_files = false;
    opts.open_file_cb.fn = [](void*, ufbx_stream*, const char*, std::size_t, const ufbx_open_file_info*) {
        return false;
    };
    ufbx_error error{};
    std::unique_ptr<ufbx_scene, decltype(&ufbx_free_scene)> scene{
        ufbx_load_memory(bytes.data(), bytes.size(), &opts, &error), ufbx_free_scene};
    if (!scene) {
        char message[512]{};
        ufbx_format_error(message, sizeof(message), &error);
        return fail(message);
    }

    std::size_t capacity = 0;
    for (const auto* mesh : scene->meshes) {
        const auto instances = mesh->instances.count;
        if (instances && mesh->num_triangles > (maxCorners - capacity) / 3 / instances)
            return fail("Model exceeds the geometry size limit");
        capacity += mesh->num_triangles * 3 * instances;
    }
    if (!capacity) return fail("No triangles in model");
    auto model = std::unique_ptr<OwnedModel>(new (std::nothrow) OwnedModel{});
    if (!model) return context.transient("Cannot allocate model");
    const ResourceMemory fallback;
    const auto& allocator = context.memory ? *context.memory : fallback;
    auto vertices = allocator.allocate(capacity * sizeof(ModelVertex), alignof(ModelVertex));
    if (!vertices) return context.transient(std::move(vertices).error());
    auto indices = allocator.allocate(capacity * sizeof(std::uint32_t), alignof(std::uint32_t));
    if (!indices) return context.transient(std::move(indices).error());
    model->vertices = std::move(*vertices);
    model->indices = std::move(*indices);
    std::size_t count = 0;
    for (const auto* mesh : scene->meshes) {
        if (auto status = appendMesh(*mesh, *model, count); !status)
            return std::unexpected(std::move(status).error());
    }
    scene.reset();
    if (!count) return fail("No visible triangles in model");

    ufbx_vertex_stream stream{model->points(), count, sizeof(ModelVertex)};
    const auto unique = ufbx_generate_indices(&stream, 1, model->elements(), count,
                                               &opts.temp_allocator, &error);
    if (!unique) return fail("Cannot generate model indices");
    if (unique < capacity) (void)model->vertices.shrink(unique * sizeof(ModelVertex));
    if (count < capacity) (void)model->indices.shrink(count * sizeof(std::uint32_t));
    model->asset = {{model->points(), unique}, {model->elements(), count}};
    return model;
}

constexpr AssetModule assets{assetDecoders(
    assetDecoder<decode<UFBX_FILE_FORMAT_OBJ>>(".obj"),
    assetDecoder<decode<UFBX_FILE_FORMAT_FBX>>(".fbx"))};
}
