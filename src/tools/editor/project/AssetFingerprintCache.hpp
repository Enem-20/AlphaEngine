#pragma once

#include "AssetFingerprint.hpp"
#include <Alpha/Engine/SaveFile.hpp>
#include <charconv>
#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <utility>

namespace Editor {
class AssetFingerprintCache {
    using Path = std::filesystem::path;
    using Text = std::string_view;
    using Entries = std::map<std::string, AssetFingerprint, std::less<>>;
    static constexpr Text header = "AlphaAssetFingerprints 1\n";
    static constexpr Text digits = "0123456789abcdef";
    Entries entries_;

    static Path location(const Path& root, bool create) {
        namespace fs = std::filesystem;
        if (!root.is_absolute() || root != root.lexically_normal()) return {};
        std::error_code ec;
        auto directory = root.root_path();
        for (const auto& part : root.relative_path()) {
            directory /= part;
            if (!fs::is_directory(fs::symlink_status(directory, ec)) || ec) return {};
        }
        if (fs::canonical(directory, ec) != directory || ec) return {};
        directory /= "build";
        auto state = fs::symlink_status(directory, ec);
        if (create && state.type() == fs::file_type::not_found) {
            fs::create_directory(directory, ec);
            if (ec) return {};
            state = fs::symlink_status(directory, ec);
        }
        if (ec || !fs::is_directory(state) || fs::canonical(directory, ec) != directory || ec) return {};
        auto file = directory / ".alpha-asset-fingerprints";
        state = fs::symlink_status(file, ec);
        if (state.type() == fs::file_type::not_found && create) return file;
        if (ec || !fs::is_regular_file(state) || fs::canonical(file, ec) != file || ec) return {};
        return file;
    }
    static bool valid(Text id, Text digest, Text identity) {
        if (id.size() != 36 || id[14] != '4' || !Text("89ab").contains(id[19]) ||
            digest.size() != 16 || digest.find_first_not_of(digits) != Text::npos ||
            identity.size() > 128 || identity.find_first_of("\r\n\t") != Text::npos || identity.contains('\0'))
            return false;
        for (unsigned i = 0; i < id.size(); ++i) {
            bool dash = i == 8 || i == 13 || i == 18 || i == 23;
            if (dash ? id[i] != '-' : !digits.contains(id[i])) return false;
        }
        return true;
    }
    static bool number(Text token, auto& result) {
        const auto end = token.data() + token.size();
        auto parsed = std::from_chars(token.data(), end, result);
        return parsed.ec == std::errc{} && parsed.ptr == end;
    }
    static bool decode(Text bytes, Entries& entries) {
        if (!bytes.starts_with(header) || !bytes.ends_with("end\n")) return false;
        bytes.remove_prefix(header.size());
        bytes.remove_suffix(4);
        while (!bytes.empty()) {
            auto end = bytes.find('\n');
            if (end == Text::npos) return false;
            auto line = bytes.substr(0, end);
            bytes.remove_prefix(end + 1);
            auto field = [&] {
                auto tab = line.find('\t');
                if (tab == Text::npos) return Text{};
                auto value = line.substr(0, tab);
                line.remove_prefix(tab + 1);
                return value;
            };
            auto id = field(), digest = field(), size = field(), stamp = field();
            AssetFingerprint file;
            if (!valid(id, digest, line) || size.empty() || stamp.empty() ||
                !number(size, file.size) || !number(stamp, file.stamp)) return false;
            file.identity = line;
            file.digest = digest;
            if (!entries.emplace(std::string(id), std::move(file)).second) return false;
        }
        return true;
    }

public:
    void load(const Path& root) {
        entries_.clear();
        auto path = location(root, false);
        if (path.empty()) return;
        auto bytes = Alpha::Engine::readDocumentFile(path);
        if (bytes && !decode(*bytes, entries_)) entries_.clear();
    }
    const AssetFingerprint* find(Text guid) const {
        auto it = entries_.find(guid);
        return it == entries_.end() ? nullptr : &it->second;
    }
    void put(std::string guid, const AssetFingerprint& file) {
        if (valid(guid, file.digest, file.identity)) entries_.insert_or_assign(std::move(guid), file);
    }
    void save(const Path& root) const {
        auto path = location(root, !entries_.empty());
        if (path.empty()) return;
        std::string bytes(header);
        for (const auto& [id, file] : entries_) {
            bytes.append(id).append("\t").append(file.digest).append("\t").append(std::to_string(file.size))
                .append("\t").append(std::to_string(file.stamp)).append("\t").append(file.identity).append("\n");
        }
        bytes += "end\n";
        std::error_code ec;
        auto state = std::filesystem::symlink_status(path, ec);
        if (std::filesystem::is_regular_file(state)) {
            auto current = Alpha::Engine::readDocumentFile(path);
            if (!current || *current == bytes) return;
        } else if (state.type() != std::filesystem::file_type::not_found) return;
        static_cast<void>(Alpha::Engine::writeDocumentFile(path, bytes));
    }
};
}
