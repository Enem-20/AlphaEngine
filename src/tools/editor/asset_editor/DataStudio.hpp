#pragma once
#include "DataSheet.hpp"
#include "StudioFiles.hpp"
#include "TextInput.hpp"

namespace Editor {
class DataStudio {
    using Path = std::filesystem::path;
    using Kind = DataSheet::Kind;
    StudioFiles* files_{};
    Path root_;
    std::vector<Path> paths_;
    Kind kind_{};
    std::size_t file_{}, selected_{}, peer_{};
    std::string before_, message_;
    std::unique_ptr<DataSheet> sheet_;
    std::map<std::string,std::string> source_;
    CodeDocument input_;
    int left_{}, top_{};
    float tick_{};
    unsigned channel_{1}, target_{};
    int lane_{}, dragging_{-1};
    bool loop_{true};
    bool active_{}, dirty_{}, confirm_{}, error_{}, typing_{}, running_{}, creating_{};
    void list(Kind, const Path& path = {});
    void load(std::size_t index);
    void compare(std::size_t index);
    void status(Status s, std::string_view ok = {});
    void select(std::size_t index);
    Status save();
    void timeline(Surface&, int y, float dt);
    void apply();
public:
    Status open(const Path&, const Path&, StudioFiles&);
    bool active() const { return active_; }
    bool dirty() const { return dirty_ || (typing_ && input_.dirty()); }
    bool typing() const { return typing_; }
    Path editPath() const {
        return creating_ || paths_.empty() || kind_ == Kind::Save ? Path{} : paths_[file_];
    }
    void draw(Surface&, const std::vector<TextInput::Input>&, Window*, float);
};
}
