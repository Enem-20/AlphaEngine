#pragma once

#if ALPHA_PS1
#include <Alpha/Engine/detail/SceneMaterialTypes.hpp>
#endif
#include <Alpha/Contracts/Material.hpp>
#if ALPHA_PACKED_GAME && __has_include(<Alpha/Engine/GameMaterials.hpp>)
#include <Alpha/Engine/detail/SceneMaterialAssets.hpp>
#endif
