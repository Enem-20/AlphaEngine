#pragma once

#include "ProjectChanges.hpp"
#include <Alpha/Json/Json.hpp>
#include <cstdint>
#include <map>
#include <optional>
#include <random>

namespace Editor {
class AssetRegistry {
    using Path = std::filesystem::path;
    using Status = Alpha::Engine::Status;
    using Entries = std::map<Path, std::string>;
    struct Scope {
        std::string_view name;
        bool file{};
    };
    static constexpr Scope scopes[]{{"assets", false}, {"src/ui", false}, {"src/scripts/lua", false}, {"src/ui.lua", true}};
    static constexpr std::string_view digits = "0123456789abcdef";

    static std::string generate() {
        static thread_local std::random_device entropy;
        std::string id;
        id.reserve(36);
        for (int word = 0; word < 4; ++word) {
            auto bits = std::uniform_int_distribution<std::uint32_t>{}(entropy);
            for (int i = 0; i < 8; ++i, bits >>= 4) {
                if (id.size() == 8 || id.size() == 13 || id.size() == 18 || id.size() == 23)
                    id += '-';
                id += id.size() == 14 ? '4' : digits[id.size() == 19 ? (bits & 3) | 8 : bits & 15];
            }
        }
        return id;
    }

    static bool valid(std::string_view id) {
        if (id.size() != 36 || id[14] != '4' || !std::string_view("89ab").contains(id[19])) return false;
        for (unsigned i = 0; i < id.size(); ++i) {
            if (i == 8 || i == 13 || i == 18 || i == 23) {
                if (id[i] != '-') return false;
            } else if (!digits.contains(id[i])) return false;
        }
        return true;
    }

    static std::string key(const Path& path) {
        auto text = path.generic_u8string();
        return {text.begin(), text.end()};
    }
    static std::string folded(std::string text) {
        for (auto& ch : text)
            if (ch >= 'A' && ch <= 'Z') ch += 'a' - 'A';
        return text;
    }
    static bool matches(const Path& relative, std::string_view name, bool allowFolder) {
        if (relative.empty() || relative.has_root_path() || !relative.has_filename() ||
            name.contains('\0') || name.contains('\\')) return false;
        for (const auto& part : relative)
            if (part == ".." || part == ".") return false;
        for (const auto& [root, file] : scopes) {
            if (name == root) return file || allowFolder;
            if (!file && name.starts_with(root) && name[root.size()] == '/') return true;
        }
        return false;
    }
    static bool contains(const Path& parent, const Path& child) {
        const auto rel = child.lexically_relative(parent);
        return !rel.empty() && *rel.begin() != "..";
    }
    struct Record {
        Path path;
        std::string quoted, digest;
    };
    struct Index {
        Entries files;
        std::map<std::string, Record, std::less<>> ids;
        std::map<std::string, std::string> names;

        Status insert(const Path& root, const Path& relative, std::string id, const Record* previous = nullptr) {
            using Alpha::Engine::fail;
            auto name = key(relative);
            if (!matches(relative, name, false)) return fail("Invalid asset path: " + name);
            auto alias = folded(name);
            if (names.contains(alias)) return fail("Asset name collision: " + name);
            for (auto slash = alias.find('/'); slash != alias.npos; slash = alias.find('/', slash + 1))
                if (names.contains(alias.substr(0, slash))) return fail("Asset folder collision: " + name);
            auto below = names.lower_bound(alias + '/');
            if (below != names.end() && below->first.starts_with(alias + '/'))
                return fail("Asset folder collision: " + name);
            auto path = root / relative;
            std::string quoted;
            if (previous && previous->path == path) quoted = previous->quoted;
            else {
                auto encoded = Alpha::Json::Codec{}.serialize(name);
                if (!encoded) return fail(encoded.error());
                quoted = std::move(*encoded);
            }
            if (!ids.emplace(id, Record{path, std::move(quoted), previous ? previous->digest : std::string{}}).second)
                return fail("Duplicate asset GUID: " + id);
            names.emplace(std::move(alias), id);
            files.emplace(std::move(path), std::move(id));
            return {};
        }
        void erase(const Path& root, const Path& source, auto&& removed) {
            auto it = files.lower_bound(source);
            while (it != files.end() && contains(source, it->first)) {
                removed(it->first, it->second);
                ids.erase(it->second);
                names.erase(folded(key(it->first.lexically_relative(root))));
                it = files.erase(it);
            }
        }
    };

    Path root_;
    Index index_;
    std::optional<std::string> before_;
    bool dirty_{};

    Path relative(const Path& path) const {
        return path.is_absolute() ? path.lexically_relative(root_) : path;
    }
    std::string unique(const Index& next) const {
        auto id = generate();
        while (index_.ids.contains(id) || next.ids.contains(id)) id = generate();
        return id;
    }
    Status read() {
        namespace fs = std::filesystem;
        using namespace Alpha::Engine;
        const auto file = root_ / "asset-guids.json";
        std::error_code ec;
        auto state = fs::symlink_status(file, ec);
        if (state.type() == fs::file_type::not_found) return {};
        if (ec || !fs::is_regular_file(state)) return fail("Cannot open asset-guids.json");
        auto bytes = readDocumentFile(file);
        if (!bytes) return fail(bytes.error());
        std::string_view json = *bytes;
        if (json.starts_with("\xef\xbb\xbf")) json.remove_prefix(3);
        auto document = Alpha::Json::Codec{}.parse(json);
        if (!document) return fail("asset-guids.json: " + document.error());
        auto* entries = document->getIf<Alpha::Json::Object>();
        if (!entries) return fail("Expected GUID to path mapping in asset-guids.json");
        for (const auto& [id, item] : *entries) {
            const auto* text = item.getIf<std::string>();
            const std::string* digest{};
            if (auto* record = item.getIf<Alpha::Json::Object>()) {
                auto file = record->find("path");
                auto hash = record->find("digest");
                if (file == record->end() || hash == record->end()) return fail("Incomplete asset record: " + id);
                text = file->second.getIf<std::string>();
                digest = hash->second.getIf<std::string>();
                if (!digest || digest->size() != 16 || digest->find_first_not_of(digits) != digest->npos)
                    return fail("Invalid asset digest: " + id);
            }
            if (!valid(id) || !text) return fail("Invalid asset GUID entry: " + id);
            Path path(std::u8string(text->begin(), text->end()));
            if (key(path) != *text) return fail("Invalid asset path: " + *text);
            if (auto status = index_.insert(root_, path, id); !status) return status;
            if (digest) index_.ids.at(id).digest = *digest;
        }
        before_ = std::move(*bytes);
        return {};
    }
public:
    Status discover(auto&& track, auto&& folder) const {
        namespace fs = std::filesystem;
        using Alpha::Engine::fail;
        std::error_code ec;
        if (fs::canonical(root_, ec) != root_ || ec || !fs::is_directory(root_, ec))
            return fail("Asset project directory changed");
        folder(root_);
        for (const auto& [name, file] : scopes) {
            auto path = root_;
            fs::file_status state;
            for (const auto& part : Path(name)) {
                path /= part;
                state = fs::symlink_status(path, ec);
                if (state.type() == fs::file_type::not_found) break;
                if (ec || fs::is_symlink(state)) return fail("Cannot index " + key(path));
                if (fs::is_directory(state)) folder(path);
            }
            if (state.type() == fs::file_type::not_found) continue;
            if (file && fs::is_regular_file(state)) {
                if (auto status = track(path); !status) return status;
                continue;
            }
            if (file || !fs::is_directory(state)) return fail("Unexpected asset type: " + key(path));
            for (fs::recursive_directory_iterator it(path, ec), end; !ec && it != end; it.increment(ec)) {
                auto entry = it->symlink_status(ec);
                if (ec) break;
                if (fs::is_directory(entry)) folder(it->path());
                if (fs::is_regular_file(entry))
                    if (auto status = track(it->path()); !status) return status;
            }
            if (ec) return fail("Cannot index " + key(path) + ": " + ec.message());
        }
        return {};
    }

    static bool managed(const Path& relative) {
        return matches(relative, key(relative), true);
    }

    Status open(const Path& root) {
        AssetRegistry next;
        std::error_code ec;
        next.root_ = std::filesystem::canonical(root, ec);
        if (ec || !std::filesystem::is_directory(next.root_, ec)) return Alpha::Engine::fail("Invalid project root");
        if (auto status = next.read(); !status) return status;
        *this = std::move(next);
        return {};
    }
    Status load(const Path& root) {
        AssetRegistry next;
        if (auto status = next.open(root); !status) return status;
        if (auto status = next.refresh(); !status) return status;
        *this = std::move(next);
        return {};
    }
    Status refresh() {
        if (root_.empty()) return Alpha::Engine::fail("No asset project");
        Index next;
        auto track = [&](const Path& path) {
            auto rel = relative(path);
            auto found = index_.names.find(folded(key(rel)));
            if (found == index_.names.end()) return next.insert(root_, rel, unique(next));
            return next.insert(root_, rel, found->second, &index_.ids.find(found->second)->second);
        };
        if (auto status = discover(track, [](const Path&) {}); !status) return status;
        if (next.files != index_.files) {
            index_ = std::move(next);
            dirty_ = true;
        }
        return {};
    }
    const Entries& entries() const { return index_.files; }
    const Path& root() const { return root_; }
    const std::string& digest(const std::string& id) const { return index_.ids.at(id).digest; }
    void setDigest(const std::string& id, std::string digest) {
        auto& current = index_.ids.at(id).digest;
        if (current != digest) {
            current = std::move(digest);
            dirty_ = true;
        }
    }
    std::string id(const Path& path) const {
        auto found = index_.files.find(root_ / path);
        return found == index_.files.end() ? std::string{} : found->second;
    }
    Path resolve(std::string_view id) const {
        auto found = index_.ids.find(id);
        return found == index_.ids.end() ? Path{} : found->second.path;
    }
    Status add(const Path& path) {
        if (root_.empty()) return Alpha::Engine::fail("No asset project");
        if (index_.files.contains(root_ / path)) return {};
        if (auto status = index_.insert(root_, relative(path), unique(index_)); !status) return status;
        dirty_ = true;
        return {};
    }
    Status move(const Path& from, const Path& to) {
        const std::pair<Path, Path> single{from, to};
        return move({&single, 1});
    }
    Status move(std::span<const std::pair<Path, Path>> changes) {
        using Alpha::Engine::fail;
        std::map<Path, Path> plan;
        for (const auto& [from, to] : changes) {
            if (root_.empty() || !managed(relative(from)) || !managed(relative(to)))
                return fail("Move outside asset directories");
            const auto source = root_ / from, target = root_ / to;
            if (source == target) continue;
            if (contains(source, target)) return fail("Cannot move a folder into itself");
            if (!plan.emplace(source, target).second) return fail("Duplicate asset move");
        }
        if (plan.empty()) return {};
        Index next = index_;
        std::vector<std::pair<Path, std::string>> moved;
        const Path* previous{};
        for (const auto& [source, target] : plan) {
            if (previous && contains(*previous, source)) return fail("Overlapping asset moves");
            previous = &source;
            next.erase(root_, source, [&](const Path& path, const std::string& id) {
                auto destination = path == source ? target : target / path.lexically_relative(source);
                moved.emplace_back(relative(destination), id);
            });
        }
        if (moved.empty()) return {};
        for (auto& [path, id] : moved)
            if (auto status = next.insert(root_, path, id, &index_.ids.at(id)); !status) return status;
        index_ = std::move(next);
        dirty_ = true;
        return {};
    }
    Status erase(const Path& path) {
        if (root_.empty() || !managed(relative(path))) return Alpha::Engine::fail("Invalid asset directory");
        index_.erase(root_, root_ / path, [&](const auto&, const auto&) { dirty_ = true; });
        return {};
    }
    std::optional<ProjectChange> change() const {
        if (!dirty_ || (!before_ && index_.files.empty())) return {};
        ProjectChange result{root_ / "asset-guids.json"};
        if (before_) result.before = *before_;
        else result.kind = ProjectChange::Kind::Create;
        const auto eol = result.before.contains("\r\n") ? "\r\n" : "\n";
        auto& bytes = result.after;
        if (result.before.starts_with("\xef\xbb\xbf")) bytes = "\xef\xbb\xbf";
        bytes += '{';
        for (const auto& [id, record] : index_.ids) {
            if (bytes.back() != '{') bytes += ',';
            bytes += eol;
            bytes += "  \"" + id + "\": ";
            if (record.digest.empty()) bytes += record.quoted;
            else bytes += "{\"path\": " + record.quoted + ", \"digest\": \"" + record.digest + "\"}";
        }
        if (!index_.ids.empty()) bytes += eol;
        bytes += '}';
        bytes += eol;
        if (bytes == result.before) return {};
        return result;
    }
    void accepted(const ProjectChange& saved) {
        if (saved.path != root_ / "asset-guids.json") return;
        before_ = saved.after;
        dirty_ = false;
    }
};
}
