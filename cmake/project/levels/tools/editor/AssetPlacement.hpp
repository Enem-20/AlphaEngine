#pragma once

#include <Alpha/Engine/SaveFile.hpp>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>

namespace Editor {
class AssetPlacement {
    using Path = std::filesystem::path;
    using Status = Alpha::Engine::Status;
    struct File {
        Path project, mirror;
        std::string bytes;
        std::optional<std::string> previous, original;
        bool exists{}, staged{}, created{};
    };
    Path assets_, build_;
    std::map<std::string, File> files_;

    static Alpha::Engine::Result<bool> regular(const Path& file) {
        namespace fs = std::filesystem;
        std::error_code ec;
        const auto folder = file.parent_path();
        if (fs::weakly_canonical(folder, ec) != folder || ec)
            return Alpha::Engine::fail("Invalid asset directory " + folder.string());
        const auto status = fs::symlink_status(file, ec);
        if (status.type() == fs::file_type::not_found) return false;
        if (ec || !fs::is_regular_file(status))
            return Alpha::Engine::fail("Invalid asset destination " + file.string());
        return true;
    }
    static bool matches(const Path& file, const std::string& bytes) {
        if (!regular(file).value_or(false)) return false;
        auto content = Alpha::Engine::readDocumentFile(file);
        return content && *content == bytes;
    }
    static Status publish(File& file) {
        using namespace Alpha::Engine;
        if (file.exists) {
            if (!matches(file.project, file.original ? *file.original : file.bytes))
                return fail("Asset changed during import");
            if (file.original) {
                if (auto status = writeDocumentFile(file.project, file.bytes); !status) return status;
                file.created = true;
            }
            return {};
        }
        auto exists = regular(file.project);
        if (!exists || *exists) return fail("Cannot create asset " + file.project.string());
        std::error_code ec;
        std::filesystem::create_directories(file.project.parent_path(), ec);
        if (ec) return fail(ec.message());
        std::ofstream output(file.project, std::ios::binary | std::ios::noreplace);
        if (!output) return fail("Cannot create asset " + file.project.string());
        output << file.bytes;
        output.close();
        if (!output) {
            std::filesystem::remove(file.project, ec);
            return fail("Cannot write asset " + file.project.string() + (ec ? " / " + ec.message() : ""));
        }
        file.created = true;
        return {};
    }
    Status rollback(std::string message, auto& invalidate) {
        for (const auto& [key, file] : files_) {
            std::error_code ec;
            if (file.created && (!matches(file.project, file.bytes) ||
                !(file.original ? bool(Alpha::Engine::writeDocumentFile(file.project, *file.original))
                                : std::filesystem::remove(file.project, ec))))
                message += " / Cannot roll back " + file.project.string();
            if (!file.staged) continue;
            if (!matches(file.mirror, file.bytes) ||
                !(file.previous ? bool(Alpha::Engine::writeDocumentFile(file.mirror, *file.previous))
                                : std::filesystem::remove(file.mirror, ec)))
                message += " / Cannot restore " + file.mirror.string();
        }
        for (const auto& [key, file] : files_)
            if (file.staged)
                if (auto status = invalidate(key); !status) message += " / " + status.error();
        return Alpha::Engine::fail(std::move(message));
    }

  public:
    AssetPlacement(Path assets, Path build) : assets_(std::move(assets)), build_(std::move(build)) {}
    Status add(const std::string& key, std::string bytes, bool keepMaterial = false, const std::string* expected = nullptr) {
        using namespace Alpha::Engine;
        const Path relative(key);
        if (assets_ == build_ || relative.has_root_path() || relative.filename().empty() ||
            relative.lexically_normal().generic_string() != key || *relative.begin() == ".." ||
            key.contains('\\') || key.contains(':') || key.contains('\0') || files_.contains(key))
            return fail("Invalid or duplicate asset path " + key);
        File file{assets_ / relative, build_ / relative, std::move(bytes), {}, {}};
        auto exists = regular(file.project);
        if (!exists) return fail(exists.error());
        file.exists = *exists;
        if (*exists) {
            auto current = readDocumentFile(file.project);
            if (!current) return fail(current.error());
            if (keepMaterial && relative.extension() == ".mat") file.bytes = std::move(*current);
            else if (expected && *current == *expected && *current != file.bytes) file.original = std::move(*current);
            else if (*current != file.bytes) return fail("A different asset already exists at " + key);
        }
        if (auto mirror = regular(file.mirror); !mirror) return fail(mirror.error());
        files_.emplace(key, std::move(file));
        return {};
    }
    Status install(auto&& invalidate, auto&& validate) {
        using namespace Alpha::Engine;
        for (auto& [key, file] : files_) {
            auto exists = regular(file.mirror);
            if (!exists) return rollback(exists.error(), invalidate);
            if (*exists) {
                auto bytes = readDocumentFile(file.mirror);
                if (!bytes) return rollback(bytes.error(), invalidate);
                if (*bytes == file.bytes) continue;
                file.previous = std::move(*bytes);
            }
            if (auto status = writeDocumentFile(file.mirror, file.bytes); !status)
                return rollback(status.error(), invalidate);
            file.staged = true;
        }
        for (const auto& [key, file] : files_)
            if (auto status = invalidate(key); !status) return rollback(status.error(), invalidate);
        for (const auto& [key, file] : files_)
            if (auto status = validate(key); !status) return rollback(status.error(), invalidate);
        for (auto& [key, file] : files_)
            if (auto status = publish(file); !status) return rollback(status.error(), invalidate);
        return {};
    }
};
}
