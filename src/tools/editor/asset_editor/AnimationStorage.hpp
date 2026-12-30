#pragma once
#include "EditorProject.hpp"
#include "AnimationDocument.hpp"
#include <Alpha/Engine/Authoring/AnimationImport.hpp>
#include <Alpha/Engine/SaveFile.hpp>
#include <filesystem>

namespace Editor {

class AnimationStorage {
    using Path = std::filesystem::path;
    using Status = Alpha::Engine::Status;
    Path root_, path_;
    const ProjectFiles* provider_{};
    const ProjectFiles& storage() const { return provider_ ? *provider_ : Editor::project.files(); }
    std::string original_;
    static Status ensure(const Path& root, const Path& folder) {
        std::error_code ec;
        Path current = root;
        for (const auto& part : folder) {
            current /= part;
            if ((!std::filesystem::create_directory(current,ec) && ec) ||
                !std::filesystem::is_directory(std::filesystem::symlink_status(current,ec)) || ec)
                return Alpha::Engine::fail("Cannot use animation directory");
        }
        return {};
    }
    static bool valid(const std::string& name) {
        return !name.empty() && name.size() <= 96 && name.find_first_of("/\\:*?\"<>|") == name.npos &&
               name.front() != '.' && name.back() != '.' && name.back() != ' ' &&
               std::ranges::none_of(name, [](unsigned char c){return c < 32;});
    }
  public:
    explicit AnimationStorage(Path root = {}, const ProjectFiles* provider = nullptr)
        : root_(std::move(root)), provider_(provider) {}
    std::vector<std::string> rigs() const {
        std::vector<std::string> names;
        auto dir=root_/"assets/animations";
        std::error_code ec;
        if (std::filesystem::is_symlink(root_/"assets",ec) || ec ||
            std::filesystem::is_symlink(dir,ec) || ec) return names;
        for (std::filesystem::directory_iterator it(dir,ec),end; it!=end && !ec; it.increment(ec)) {
            if (it->is_symlink(ec) || !it->is_regular_file(ec) || !matches(it->path())) continue;
            auto bytes=it->path().stem().stem().u8string();
            names.emplace_back(bytes.begin(),bytes.end());
        }
        std::ranges::sort(names);
        return names;
    }
    Alpha::Engine::Result<Anim::Asset> donor(const std::string& name) const {
        AnimationStorage reader(root_);
        AnimationDocument document;
        if (auto s=reader.load(file(name),document); !s) return Alpha::Engine::fail(s.error());
        return document.asset();
    }
    std::vector<std::string> sources() const {
        std::vector<std::string> result;
        for (auto folder : {"animation-sources","imports","assets"}) {
            const auto dir = root_/folder;
            std::error_code error;
            if (std::filesystem::is_symlink(dir,error) || error) continue;
            for (std::filesystem::recursive_directory_iterator it(dir,std::filesystem::directory_options::skip_permission_denied,error),end;
                 it!=end && !error; it.increment(error)) {
                if (!it->is_regular_file(error) || it->is_symlink(error) ||
                    !Alpha::Engine::Authoring::AnimationImport::accepts(it->path())) continue;
                auto bytes = it->path().lexically_relative(root_).generic_u8string();
                result.emplace_back(bytes.begin(),bytes.end());
            }
        }
        std::ranges::sort(result);
        return result;
    }
    Alpha::Engine::Result<Alpha::Engine::Authoring::AnimationSource> model(std::string_view key, unsigned fps) const {
        return Alpha::Engine::Authoring::AnimationImport::model(root_,key,fps);
    }
    const Path& path() const { return path_; }
    static bool matches(const Path& p) { return p.filename().u8string().ends_with(u8".anim.json"); }
    std::string name() const {
        auto utf8 = path_.stem().stem().u8string();
        return std::string(utf8.begin(),utf8.end());
    }
    Path file(const std::string& name) const {
        if (!valid(name)) return {};
        auto bytes = name+".anim.json";
        return root_/"assets/animations"/std::u8string(bytes.begin(),bytes.end());
    }
    Status load(const Path& path, AnimationDocument& document) {
        using namespace Alpha::Engine;
        if (!matches(path)) return fail("Select an .anim.json asset");
        auto relative = path.lexically_relative(root_/"assets");
        if (relative.empty()) return fail("Select a project asset");
        auto source = root_/"assets";
        std::error_code ec;
        if (std::filesystem::is_symlink(source,ec) || ec) return fail("Expected a local asset directory");
        for (const auto& part : relative) {
            source /= part;
            if (part == ".." || std::filesystem::is_symlink(source,ec) || ec) return fail("Cannot open animation asset");
        }
        if (std::filesystem::file_size(path,ec) > 16*1024*1024 || ec) return fail("Missing or oversized animation file");
        auto bytes = storage().read(path);
        if (!bytes) return fail(bytes.error());
        if (bytes->size() > 16*1024*1024) return fail("Oversized animation file");
        auto parsed = Anim::File::decode(*bytes);
        if (!parsed) return fail(parsed.error());
        document.install(std::move(*parsed));
        path_ = path;
        original_ = std::move(*bytes);
        return {};
    }
    Status save(AnimationDocument& document, const std::string& name, bool copy = false) {
        using namespace Alpha::Engine;
        auto target = copy || path_.empty() ? file(name) : path_;
        if (target.empty()) return fail("Enter a file name without a path or extension");
        auto bytes = Anim::File::encode(document.asset());
        if (!bytes) return fail(bytes.error());
        if (target == path_) {
            std::error_code ec;
            auto current = storage().read(path_);
            if (!current || *current != original_ || std::filesystem::is_symlink(path_,ec) || ec)
                return fail("File changed outside the editor. Use Save As");
            if (auto status = storage().write(path_,*current,*bytes); !status) return status;
        } else {
            if (auto status = ensure(root_,"assets/animations"); !status) return status;
            if (auto status = createDocumentFile(target,*bytes); !status) return status;
        }
        path_ = target;
        original_ = std::move(*bytes);
        document.saved();
        return {};
    }
};
}
