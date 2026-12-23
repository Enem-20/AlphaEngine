#pragma once

#include "SearchPattern.hpp"
#include <Alpha/Engine/SaveFile.hpp>
#include <SDL3/SDL_stdinc.h>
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
};

struct ProjectChanges {
    using Path = std::filesystem::path;
    static bool inside(const Path& root, const Path& path) {
        const auto relative = path.lexically_relative(root);
        std::error_code error;
        return !relative.empty() && *relative.begin() != ".." && std::filesystem::canonical(path, error) == path &&
               !error && std::filesystem::is_regular_file(path, error) && !error;
    }
    static bool text(std::string_view input) {
        const auto* cursor = input.data();
        auto size = input.size();
        while (size) {
            const auto byte = static_cast<unsigned char>(*cursor);
            if (byte < 128) {
                if (byte < 32 && byte != '\n' && byte != '\r' && byte != '\t' && byte != '\f') return false;
                ++cursor;
                --size;
            } else {
                const auto before = size;
                if (SDL_StepUTF8(&cursor, &size) == SDL_INVALID_UNICODE_CODEPOINT && before - size != 3)
                    return false;
            }
        }
        return true;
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

    static Alpha::Engine::Status commit(const Path& root, std::span<const ProjectChange> changes) {
        using namespace Alpha::Engine;
        auto matches = [&](const ProjectChange& change, std::string_view expected) {
            if (!inside(root, change.path)) return false;
            std::error_code error;
            if (std::filesystem::file_size(change.path, error) != expected.size() || error) return false;
            auto current = readDocumentFile(change.path);
            return current && *current == expected;
        };
        for (const auto& change : changes)
            if (!change.draft && !matches(change, change.before))
                return fail("File changed since preview: " + change.path.filename().string());
        auto it = changes.begin();
        Status status{};
        for (; it != changes.end(); ++it) {
            if (it->draft) continue;
            if (!matches(*it, it->before)) {
                status = fail("File changed during replacement: " + it->path.filename().string());
                break;
            }
            status = writeDocumentFile(it->path, it->after);
            if (!status) {
                status.error() += " / " + it->path.filename().string();
                break;
            }
        }
        if (!status)
            while (it != changes.begin()) {
                --it;
                if (it->draft) continue;
                if (!matches(*it, it->after) || !writeDocumentFile(it->path, it->before))
                    status.error() += " / Cannot roll back " + it->path.filename().string();
            }
        return status;
    }
};
}
