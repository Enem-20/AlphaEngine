#pragma once
#include "PlayApi.hpp"
#include "StudioFiles.hpp"
#include "TextInput.hpp"

namespace Editor {
class Document;
class StudioHost {
    struct Active;
    std::unique_ptr<Active> state_;
    StudioFiles files_;

  public:
    StudioHost();
    ~StudioHost();
    static std::string_view command(const std::filesystem::path& file);
    static bool handles(std::string_view command);
    Status open(std::string_view command, const std::filesystem::path& file, std::span<const ComponentSource> types,
                std::function<bool(const std::filesystem::path&)> modified,
                std::shared_ptr<const PlayApi> module = {}, const Document* document = nullptr);
    bool active() const { return bool(state_); }
    auto changes() { return std::exchange(files_.changes, {}); }
    bool typing() const;
    void draw(Surface&, const std::vector<TextInput::Input>&, Window*, float dt, GameFrame& frame, Runtime* runtime = nullptr);
};
} // namespace Editor
