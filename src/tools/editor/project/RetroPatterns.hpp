#pragma once
#include "ProjectFiles.hpp"
#if __has_include(<Alpha/Engine/Authoring/TileEdits.hpp>)
#include <Alpha/Engine/Authoring/TileEdits.hpp>
#else
#include "../../../engine/authoring/TileEdits.hpp"
#endif
#include <Alpha/Engine/SaveFile.hpp>
#include <filesystem>

namespace Editor {
class RetroPatterns {
    using Data = Alpha::Authoring::TileEdits;
    using Path = std::filesystem::path;
    using Status = Alpha::Engine::Status;
    Data original_;
    Path override_;
    std::string snapshot_;
    struct Change {
        unsigned tile, row, value;
    };
    std::vector<Change> changes_;

    static Alpha::Engine::Result<std::string> read(const Path& file) {
        namespace fs = std::filesystem;
        std::error_code ec;
        if (!fs::is_regular_file(fs::symlink_status(file,ec)) || fs::file_size(file,ec) > 50000)
            return Alpha::Engine::fail("Missing or invalid Mega Drive pattern data");
        return Alpha::Engine::readDocumentFile(file);
    }
    bool cleanDirectory() const {
        namespace fs = std::filesystem;
        std::error_code ec;
        auto state = fs::symlink_status(override_.parent_path(),ec);
        return fs::is_directory(state) || state.type() == fs::file_type::not_found;
    }
public:
    Data data;
    bool dirty() const { return !changes_.empty(); }
    Status load(const Path& root, const Path& file) {
        namespace fs = std::filesystem;
        using namespace Alpha::Engine;
        Data baseline;
        auto bytes = read(file);
        if (!bytes || !baseline.decode(*bytes)) return fail("Invalid source patterns");
        auto name = file.stem().string();
        if (name.empty() || name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_")
            != name.npos) return fail("Invalid scene name");
        RetroPatterns draft;
        draft.override_ = root/"retro"/(name+".mdedit");
        if (!draft.cleanDirectory()) return fail("Expected a local retro directory");
        std::error_code ec;
        if (fs::symlink_status(draft.override_,ec).type() != fs::file_type::not_found) {
            auto edit = read(draft.override_);
            if (!edit || !draft.data.decode(*edit) || !baseline.accepts(draft.data))
                return fail("Override is invalid or out of date. Move it aside and rescan.");
            draft.snapshot_ = std::move(*edit);
        } else draft.data = baseline;
        draft.original_ = draft.data;
        *this = std::move(draft);
        return {};
    }
    void color(unsigned index, unsigned word) {
        if (index >= data.colors.size() || word & ~0x0eee || data.colors[index] == word) return;
        changes_.push_back({0,index,data.colors[index]});
        data.colors[index] = static_cast<unsigned short>(word);
    }
    void paint(unsigned tile, unsigned x, unsigned y, unsigned pen) {
        if (tile >= data.tiles.size() || x>=8 || y>=8 || data.pixel(tile,x,y) == pen) return;
        auto row = data.tiles[tile][y];
        if (data.paint(tile,x,y,pen)) changes_.push_back({tile,y,row});
    }
    void undo() {
        if (!dirty()) return;
        auto [tile,row,value] = changes_.back();
        changes_.pop_back();
        if (tile) data.tiles[tile][row] = value;
        else data.colors[row] = static_cast<unsigned short>(value);
    }
    void discard() { data = original_; changes_.clear(); }
    Status save(const ProjectFiles* files = nullptr) {
        using namespace Alpha::Engine;
        if (!dirty() || !cleanDirectory()) return fail("No edits or invalid directory");
        std::error_code ec;
        std::filesystem::create_directory(override_.parent_path(),ec);
        if (ec || !cleanDirectory()) return fail("Cannot create retro folder");
        auto updated = data.encode();
        Status s;
        if (snapshot_.empty()) s = createDocumentFile(override_,updated);
        else {
            auto last = read(override_);
            if (!last || *last != snapshot_) return fail("Another editor changed this file. Reload first.");
            if (files) {
                auto access = files->access(override_);
                if (!SaveCheckout::writable(access.state))
                    return fail("Check out this override before saving it");
                s = files->write(override_,snapshot_,updated);
            } else s = writeDocumentFile(override_,updated);
        }
        if (s) {
            snapshot_ = std::move(updated);
            original_ = data;
            changes_.clear();
        }
        return s;
    }
};
}
