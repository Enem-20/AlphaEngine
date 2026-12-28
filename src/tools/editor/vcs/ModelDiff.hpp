#pragma once
#include "Surface.hpp"
#include <filesystem>
#include <memory>
#include <string_view>

namespace Editor::Vcs {
class ModelDiff {
public:
    struct Counts {
        unsigned vertices{}, triangles{}, changedVertices{}, changedTriangles{};
    };
    struct Stats { Counts before{}, after{}; };

    ModelDiff();
    ~ModelDiff();
    ModelDiff(ModelDiff&&) noexcept;
    ModelDiff& operator=(ModelDiff&&) noexcept;
    static bool supports(const std::filesystem::path& file);
    [[nodiscard]] Status load(const std::filesystem::path& file,std::string_view a,std::string_view b);
    Stats stats() const;
    void draw(Surface&,GameFrame&,Box);
private:
    struct View;
    std::unique_ptr<View> view_;
};
}
