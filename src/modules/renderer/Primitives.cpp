#include "Primitives.hpp"
#include <Alpha/Engine/Serialization.hpp>
#include <Alpha/Engine/detail/Primitive.hpp>

namespace Alpha::Engine::Render {

Result<MeshData> primitive(std::string_view shape, std::uint32_t segments) {
    MeshData mesh;
    if (auto status = detail::primitives::generate(mesh, shape, segments, binary::maxElements); !status)
        return fail(status.error());
    return mesh;
}

}
