#pragma once

#include "ComponentCode.hpp"
#include "ComponentScenes.hpp"
#include "ProjectChanges.hpp"

namespace Editor {
struct ComponentPatch {
    using Path = std::filesystem::path;
    using Status = Alpha::Engine::Status;
    using Kind = ProjectChange::Kind;
    std::string from, to;
    std::vector<ProjectChange> files;
    std::size_t references{};
    bool missingSource{};

    static bool candidate(const Path& root, const Path& path) {
        return path.parent_path() == root / "src/components" &&
               (path.extension() == ".hpp" || path.extension() == ".cpp");
    }
    static bool standalone(const Path& root, const Path& path) {
        if (!candidate(root, path)) return false;
        const auto header = Path(path).replace_extension(".hpp");
        if (!ProjectChanges::inside(root, header)) return false;
        const auto text = Alpha::Engine::readDocumentFile(header);
        if (!text) return true;
        const auto name = path.stem().string();
        if (!text->contains("Components")) return false;
        for (auto keyword : {std::string_view("struct"), std::string_view("class")}) {
            for (auto pos = text->find(keyword); pos != std::string::npos; pos = text->find(keyword, pos+1)) {
                const auto word = text->find_first_not_of(" \r\n\t", pos + keyword.size());
                if (word != std::string::npos && text->compare(word, name.size(), name) == 0 &&
                    text->find_first_of(" \r\n\t{:", word) == word + name.size()) return true;
            }
        }
        return false;
    }
    static bool reserved(std::string_view name) {
        return name == "Velocity" || name == "Spin" || name == "SceneExit" || name == "PlayerInput";
    }
    static bool scene(const Path& path) {
        return path == "assets/scenes.json" || (path.extension() == ".json" &&
               (path.generic_string().starts_with("assets/scenes/") || path.generic_string().starts_with("assets/origins/")));
    }
    static bool code(const Path& path) {
        auto ext = path.extension();
        return ext == ".cpp" || ext == ".hpp" || ext == ".h" || ext == ".cxx" || ext == ".cc" ||
               ext == ".inl" || ext == ".inc" || ext == ".lua" || ext == ".cmake" || path.filename() == "CMakeLists.txt";
    }
    static Alpha::Engine::Result<ComponentPatch> plan(const Path& root, const Path& selected, const Path& target) {
        using namespace Alpha::Engine;
        namespace fs = std::filesystem;
        if (!standalone(root, selected) || !ProjectChanges::inside(root, selected))
            return fail("Invalid component source");
        ComponentPatch patch;
        patch.from = selected.stem().string();
        if (reserved(patch.from)) return fail("The engine requires this component: " + patch.from);
        const auto folder = selected.parent_path();
        const auto header = folder / (patch.from + ".hpp");
        const auto source = folder / (patch.from + ".cpp");
        std::error_code ec;
        if (!target.empty()) {
            patch.to = target.stem().string();
            if (target.parent_path() != folder || target.extension() != selected.extension() ||
                !ComponentCode::identifier(patch.to) || reserved(patch.to))
                return fail("Choose a valid component name and keep the extension");
            for (auto ext : {".hpp", ".cpp"}) {
                if (fs::symlink_status(folder / (patch.to + ext), ec).type() != fs::file_type::not_found)
                    return fail("Component destination is occupied: " + patch.to + ext);
            }
        }
        patch.missingSource = fs::symlink_status(source, ec).type() == fs::file_type::not_found;
        fs::recursive_directory_iterator it(root, ec), end;
        for (; !ec && it != end; it.increment(ec)) {
            auto file = it->path();
            auto rel = file.lexically_relative(root);
            auto leaf = file.filename().string();
            const auto status = it->symlink_status(ec);
            if (ec) break;
            if (leaf.starts_with('.') || rel == "build" || rel == "external" || rel == "backups" ||
                leaf == "node_modules" || leaf == "CMakeFiles" || leaf.starts_with("cmake-build-")) {
                it.disable_recursion_pending();
                continue;
            }
            if (file == header || file == source || fs::is_directory(status)) continue;
            if (!scene(rel) && !code(rel)) continue;
            if (!fs::is_regular_file(status)) return fail("Cannot check component references in " + rel.generic_string());
            auto original = readDocumentFile(file);
            if (!original) return fail("Cannot read " + rel.generic_string());
            if (!original->contains(patch.from) && !(scene(rel) && original->contains("\\u"))) continue;
            auto text = *original;
            auto rewrite = scene(rel) ? ComponentScenes::rewrite(text, patch.from, patch.to)
                                      : ComponentCode::rewrite(rel, text, patch.from, patch.to, false);
            if (!rewrite) return fail(rel.generic_string() + rewrite.error());
            if (text != *original)
                patch.files.push_back({file, std::move(*original), std::move(text)});
        }
        if (ec) return fail("Cannot scan project: " + ec.message());
        patch.references = patch.files.size();
        for (const auto& file : {header, source}) {
            if (file == source && patch.missingSource) continue;
            if (!ProjectChanges::inside(root, file)) return fail("Invalid component path: " + file.string());
            auto original = readDocumentFile(file);
            if (!original) return fail(original.error());
            if (!patch.to.empty()) {
                auto updated = *original;
                if (auto status = ComponentCode::rewrite(file, updated, patch.from, patch.to, true); !status)
                    return fail(status.error());
                auto next = folder / (patch.to + file.extension().string());
                patch.files.push_back({.path = next, .after = std::move(updated), .kind = Kind::Create});
            }
            patch.files.push_back({.path = file, .before = std::move(*original), .kind = Kind::Remove});
        }
        return patch;
    }
    Status checkReferences(const Path& root, ProjectChangeDirection direction) const {
        const auto& name = direction == ProjectChangeDirection::Undo ? to : from;
        const auto& dest = direction == ProjectChangeDirection::Undo ? from : to;
        const auto folder = root / "src/components";
        if (name.empty()) {
            std::error_code ec;
            if (missingSource && std::filesystem::exists(folder / (dest + ".cpp"), ec))
                return Alpha::Engine::fail("New implementation exists for " + dest);
            return {};
        }
        auto current = plan(root, folder / (name + ".hpp"), dest.empty() ? Path{} : folder / (dest + ".hpp"));
        if (!current) return Alpha::Engine::fail(current.error());
        if (current->missingSource != missingSource) return Alpha::Engine::fail("Component file set changed");
        for (const auto& change : std::span(current->files).first(current->references))
            if (std::ranges::find(files, change.path, &ProjectChange::path) == files.end())
                return Alpha::Engine::fail("New component reference: " + change.path.filename().string());
        return {};
    }
};
}
