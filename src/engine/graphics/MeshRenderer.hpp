#pragma once

#include <Alpha/Engine/Asset.hpp>
#include <Alpha/Engine/Camera3D.hpp>

namespace Alpha::Engine {

struct MeshRenderer {
    static constexpr auto type = "Alpha.MeshRenderer.v1";
    AssetRef<Model> model;
};

}
