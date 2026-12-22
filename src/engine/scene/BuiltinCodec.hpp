#pragma once

#include <Alpha/Engine/GameObject.hpp>
#include <Alpha/Contracts/Material.hpp>

namespace Alpha::Engine::detail {

template<class T> ComponentCodec builtinCodec() { return componentCodec<T>(); }
template<> ComponentCodec builtinCodec<Material>();

}
