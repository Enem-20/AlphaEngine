#pragma once
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace Editor {
class ShaderSources {
  public:
    using Files = std::map<std::string, std::filesystem::file_time_type>;
    static Files scan(std::filesystem::path root) {
        namespace fs = std::filesystem;
        Files files;
        std::error_code ec;
        for (fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end;
             !ec && it != end; it.increment(ec)) {
            auto ext = it->path().extension();
            if (ext != ".slang" && ext != ".slangh" && ext != ".shade" && ext != ".avariant" && ext != ".mat") continue;
            if (it->is_symlink(ec) || !it->is_regular_file(ec)) continue;
            auto stamp = it->last_write_time(ec);
            if (!ec) files.emplace(it->path().lexically_relative(root).generic_string(), stamp);
        }
        return files;
    }

  private:
    Files known_;
    std::vector<std::string> materials_;
    bool initialized_{};

  public:
    const auto& materials() const { return materials_; }
    void each(auto visit) const {
        for (const auto& [path, stamp] : known_)
            if (!path.ends_with(".slangh")) visit(path);
    }
    void update(Files files, auto changed) {
        if (initialized_ && files == known_) return;
        bool header = false;
        auto record = [&](const std::string& key) {
            if (key.ends_with(".slangh")) header = true;
            else changed(key);
        };
        materials_.clear();
        for (const auto& [key, stamp] : files) {
            if ((key.ends_with(".slang") && !key.ends_with(".compute.slang")) || key.ends_with(".shade") ||
                key.ends_with(".avariant"))
                materials_.push_back(key);
            if (!initialized_) continue;
            auto previous = known_.find(key);
            if (previous == known_.end() || previous->second != stamp) record(key);
        }
        for (const auto& [key, stamp] : known_)
            if (!files.contains(key)) record(key);
        initialized_ = true;
        known_ = std::move(files);
        if (header)
            for (const auto& [key, stamp] : known_)
                if (key.ends_with(".slang") || key.ends_with(".avariant")) changed(key);
    }
};
}
