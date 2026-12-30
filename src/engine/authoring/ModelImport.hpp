#pragma once

#include <Alpha/Engine/Authoring/AssetInput.hpp>
#include <Alpha/Contracts/ModelBuffer.hpp>
#include <algorithm>
#include <filesystem>
#include <map>
#include <optional>

namespace Alpha::Engine::Authoring {
struct ModelImport {
    using Path = std::filesystem::path;
    using Text = std::string_view;
    using Buffer = Alpha::Engine::model_source::Buffer;
    struct Part {
        std::string name, mesh, material;
        std::optional<Buffer> geometry{};
    };
    struct File {
        std::string path, data;
        bool editable{};
    };
    std::string key, warning;
    std::vector<Part> parts;
    std::vector<File> files;
    std::vector<Path> dependencies;
    std::map<std::string, std::string> paints;

    static std::string clean(Text value) {
        std::string name;
        for (unsigned char c : value.substr(0, 28))
            name += (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ? char(c) : '_';
        return name.empty() ? "Model" : name;
    }
    static std::string directory(Text path) {
        std::uint64_t id = 14695981039346656037ull;
        for (unsigned char c : path) id = (id ^ c) * 1099511628211ull;
        return clean(Path(path).stem().string()).substr(0, 15) + "_" + std::to_string(id);
    }
    static std::string relative(Text value) {
        std::string name(value);
        std::replace(name.begin(), name.end(), '\\', '/');
        if (name.empty() || name.front() == '/' || name.find("..") != name.npos ||
            name.find(':') != name.npos || name.find('\0') != name.npos) return {};
        return Path(name).lexically_normal().generic_string();
    }
    static std::string library(Text input) {
        while (!input.empty()) {
            auto end = input.find_first_of("\r\n");
            auto line = input.substr(0, end);
            input.remove_prefix(end == Text::npos ? input.size() : end + 1);
            auto pos = line.find_first_not_of(" \t");
            if (pos == Text::npos) continue;
            line.remove_prefix(pos);
            if (!line.starts_with("mtllib ") && !line.starts_with("mtllib\t")) continue;
            line.remove_prefix(7);
            while (!line.empty() && (line.front() == ' ' || line.front() == '\t')) line.remove_prefix(1);
            while (!line.empty() && (line.back() == ' ' || line.back() == '\t')) line.remove_suffix(1);
            if (line.size() >= 2 && line.front() == '"' && line.back() == '"') line = line.substr(1, line.size()-2);
            return relative(line);
        }
        return {};
    }
    std::string adjacent(const Path& root, const std::string& name, std::size_t limit) {
        namespace fs = std::filesystem;
        // Empty source paths denote self-contained snapshots (e.g. a VCS
        // revision). Never resolve their dependencies against the live tree.
        if (root.empty() || name.empty()) return {};
        dependencies.push_back(root/name);
        std::error_code ec;
        auto path = fs::canonical(root / name, ec);
        if (ec || !fs::is_regular_file(path, ec) || ec || fs::file_size(path, ec) > limit || ec ||
            path.lexically_relative(root).generic_string().starts_with("..")) return {};
        auto data = assetBytes(path,limit);
        return data ? std::move(*data) : std::string{};
    }

    static bool image(const Path& source) {
        auto ext = source.extension().string();
        for (auto& c : ext) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
        return ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".bmp";
    }
    Status importLibrary(const Path& folder, Text libraryKey, Text contents);
    static Result<ModelImport> read(const Path& source, std::string key, bool preview = false,
                                    Buffer* unsplit = nullptr);
    static Result<ModelImport> decode(const Path& source, std::string key, Text bytes,
                                      bool preview = false, Buffer* unsplit = nullptr);
};
}
