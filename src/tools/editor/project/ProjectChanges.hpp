#pragma once

#include "SearchPattern.hpp"
#include "EditorProject.hpp"
#include <Alpha/Engine/SaveFile.hpp>
#include <filesystem>
#include <span>
#include <vector>

namespace Editor {
struct ProjectChange {
    std::filesystem::path path;
    std::string before, after;
    bool draft{};
    std::size_t count{};
    SearchSpan first{};
    std::string preview;
    enum class Kind { Edit, Create, Remove };
    Kind kind{Kind::Edit};

    bool creating(ProjectChangeDirection direction) const {
        return kind == (direction == ProjectChangeDirection::Replace ? Kind::Create : Kind::Remove);
    }

    const std::string& source(ProjectChangeDirection direction) const {
        return direction == ProjectChangeDirection::Replace ? before : after;
    }
    const std::string& target(ProjectChangeDirection direction) const {
        return direction == ProjectChangeDirection::Replace ? after : before;
    }
};

struct ProjectChanges {
    using Path = std::filesystem::path;
    static bool inside(const Path& root, const Path& path) {
        const auto relative = path.lexically_relative(root);
        std::error_code error;
        return !relative.empty() && *relative.begin() != ".." && std::filesystem::canonical(path, error) == path &&
               !error && std::filesystem::is_regular_file(path, error) && !error;
    }
    static auto normalized(std::string_view bytes) {
        if (bytes.starts_with("\xef\xbb\xbf")) bytes.remove_prefix(3);
        std::string result(bytes);
        std::erase(result, '\r');
        return result;
    }
    struct FileText {
        std::string_view original;
        std::size_t raw{}, position{};
        bool crlf{}, hasCR{};
        explicit FileText(std::string_view bytes)
            : original(bytes), raw(bytes.starts_with("\xef\xbb\xbf") ? 3 : 0), crlf(bytes.contains("\r\n")),
              hasCR(bytes.contains('\r')) {}
        std::size_t seek(std::size_t offset) {
            if (offset > position) {
                if (!hasCR) {
                    raw += offset - position;
                    position = offset;
                } else {
                    while (position < offset && raw < original.size())
                        if (original[raw++] != '\r') ++position;
                }
            }
            return raw;
        }
        void append(std::string& out, std::string_view replacement) const {
            if (!crlf) out += replacement;
            else for (char c : replacement) {
                if (c == '\n') out += '\r';
                out += c;
            }
        }
    };

    using Progress = ProjectProgress;

    static Alpha::Engine::Status commit(const Path& root, std::span<const ProjectChange> changes,
                                         ProjectChangeDirection direction = ProjectChangeDirection::Replace,
                                         std::stop_token stop = {}, Progress progress = nullptr, void* context = nullptr) {
        return Editor::project.files().commit(root, changes, direction, stop, progress, context);
    }
};
}
