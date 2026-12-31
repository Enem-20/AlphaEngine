#pragma once
#include <Alpha/Engine/detail/CartridgeScene.hpp>

namespace Alpha::Engine {
using GameObject = detail::CartridgeScene<32, Sprite, MegaDrive::Body2D, MegaDrive::Body3D>::Scene::Object;
}
