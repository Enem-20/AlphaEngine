#pragma once

#include <Alpha/Engine/Asset.hpp>
#include <cstdint>
#include <string_view>
#include <vector>

namespace Alpha::Engine::Render {

struct MeshData {
    std::vector<ModelVertex> vertices;
    std::vector<std::uint32_t> indices;
};

[[nodiscard]] Result<MeshData> primitive(std::string_view shape, std::uint32_t segments);

}
