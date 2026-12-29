#pragma once
#include "TextInput.hpp"
#include <memory>

namespace Editor {
struct StudioFiles;
class ShaderStudio {
    struct State;
    std::unique_ptr<State> state_;
    StudioFiles* files_{};

  public:
    ShaderStudio();
    ~ShaderStudio();
    void files(StudioFiles* files) { files_ = files; }
    Status open(const std::filesystem::path& file = {});
    bool active() const;
    std::filesystem::path editPath() const;
    void previewControls(Surface&, int x);
    bool dirty() const;
    bool typing() const;
    void draw(Surface&, const std::vector<TextInput::Input>&, Window*, float dt, GameFrame& frame, Runtime* runtime = nullptr);
};
}
