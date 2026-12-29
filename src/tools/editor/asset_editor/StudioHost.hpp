#pragma once
#include "PlayApi.hpp"
#include "StudioFiles.hpp"
#include "vcs/FileActions.hpp"
#include "TextInput.hpp"

namespace Editor {
class Document;
class StudioHost {
    struct Active;
    std::unique_ptr<Active> state_;
    StudioFiles files_;
    std::filesystem::path checkout_;

  public:
    StudioHost();
    ~StudioHost();
    static std::string_view command(const std::filesystem::path& file);
    static bool handles(std::string_view command);
    Status open(std::string_view command, const std::filesystem::path& file, std::span<const ComponentSource> types,
                std::function<bool(const std::filesystem::path&)> modified,
                std::shared_ptr<const PlayApi> module = {}, Document* document = nullptr, Vcs::FileIntent intent = {});
    bool active() const { return bool(state_); }
    void inUse(std::function<bool(const std::filesystem::path&)> check) { files_.inUse = std::move(check); }
    bool dirty() const;
    bool writing() const;
    void poll();
    std::filesystem::path editPath() const;
    Status review(const std::filesystem::path&, Vcs::FileIntent);
    auto changes() { return std::exchange(files_.changes, {}); }
    auto takeCheckout() { return std::exchange(checkout_, {}); }
    bool typing() const;
    void draw(Surface&, const std::vector<TextInput::Input>&, Window*, float dt, GameFrame& frame, Runtime* runtime = nullptr);
};
} // namespace Editor
