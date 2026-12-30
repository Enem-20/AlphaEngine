#include <Alpha/Engine/Asset.hpp>
#include <Alpha/Engine/Module.hpp>
#include <ResourceMemory.hpp>
#include "ModelSource.hpp"
#include <Alpha/Contracts/ModelBuffer.hpp>

#include <cmath>
#include <limits>
#include <memory>
#include <new>
#include <span>
#include <string_view>

namespace {
using namespace Alpha::Engine;

struct OwnedModel {
    ResourceBlock vertices;
    ResourceBlock indices;
    Model asset;

    ModelVertex* points() const { return reinterpret_cast<ModelVertex*>(vertices.data()); }
    std::uint32_t* elements() const { return reinterpret_cast<std::uint32_t*>(indices.data()); }
};

template<ufbx_file_format format>
Result<std::unique_ptr<OwnedModel>> decode(std::span<const std::byte> bytes, AssetDecodeContext& context) {
    auto data = model_source::open(bytes, format);
    if (!data) return fail(data.error());
    const auto capacity = data->capacity;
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
    auto size = model_source::extract(*data, *model, nullptr);
    if (!size) return fail(size.error());
    const auto [unique, count] = *size;
    if (unique < capacity) (void)model->vertices.shrink(unique * sizeof(ModelVertex));
    if (count < capacity) (void)model->indices.shrink(count * sizeof(std::uint32_t));
    model->asset = {{model->points(), unique}, {model->elements(), count}};
    return model;
}

Result<std::unique_ptr<OwnedModel>> binary(std::span<const std::byte> bytes, AssetDecodeContext& context) {
    auto size = model_source::validate(bytes);
    if (!size) return fail(size.error());
    auto model = std::unique_ptr<OwnedModel>(new (std::nothrow) OwnedModel{});
    if (!model) return context.transient("Cannot allocate model");
    const ResourceMemory fallback;
    const auto& allocator = context.memory ? *context.memory : fallback;
    auto data = allocator.allocate(bytes.size() - 12, alignof(ModelVertex));
    if (!data) return context.transient(std::move(data).error());
    model->vertices = std::move(*data);
    std::memcpy(model->points(), bytes.data() + 12, bytes.size() - 12);
    auto* indices = reinterpret_cast<const std::uint32_t*>(model->points() + size->vertices);
    model->asset = {{model->points(), size->vertices}, {indices, size->indices}};
    return model;
}

constexpr AssetModule assets{assetDecoders(
    assetDecoder<binary>(".amesh"),
    assetDecoder<decode<UFBX_FILE_FORMAT_OBJ>>(".obj"),
    assetDecoder<decode<UFBX_FILE_FORMAT_FBX>>(".fbx"))};
}
