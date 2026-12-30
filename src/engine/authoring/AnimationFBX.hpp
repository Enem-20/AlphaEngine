#pragma once
#include <Alpha/Engine/Authoring/AnimationSource.hpp>

namespace Alpha::Engine::Authoring {
class AnimationFBX {
  public:
    static Result<AnimationSource> read(std::string_view file, unsigned fps = 30,
                                        const std::filesystem::path& directory={}, bool textures=false);
};
}
