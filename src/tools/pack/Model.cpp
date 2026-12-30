#include "Pack.hpp"
#include <ModelSource.hpp>
#include <Alpha/Contracts/ModelBuffer.hpp>

namespace pack {
Bytes model(const fs::path& path) {
    namespace source = Alpha::Engine::model_source;
    const auto ext = lower(utf8(path.extension()));
    auto bytes = read(path, 2 * source::budget);
    const auto data = std::as_bytes(std::span(bytes));
    if (ext == ".amesh") {
        if (auto result = source::validate(data); !result) error(result.error());
        return bytes;
    }
    auto input = source::open(data, ext == ".fbx" ? UFBX_FILE_FORMAT_FBX : UFBX_FILE_FORMAT_OBJ);
    if (!input) error(input.error());
    source::Buffer buffer(input->capacity);
    auto size = source::extract(*input, buffer, nullptr);
    if (!size) error(size.error());
    buffer.vertices.resize(size->vertices);
    buffer.indices.resize(size->indices);
    return buffer.encode();
}
}
