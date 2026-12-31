#pragma once
#include "EditorProject.hpp"
#include "BehaviorEmission.hpp"
#include "ProjectChanges.hpp"

namespace Editor::Behavior {
struct Compiler {
    static Result<std::string> generate(const Graph& graph, const Bindings& fields, const std::string& name,
                                        const Catalog& catalog = {}) {
        auto program = Program::compile(graph, fields, name, catalog);
        if (!program) return fail(program.error());
        return Emission{*program}.generate();
    }
    static Result<ProjectChange> stage(const std::filesystem::path& path, const Graph& graph, const Bindings& fields,
                                       const Catalog& catalog, ProjectFiles::Reader read = Editor::project.files().read) {
        std::string name = path.stem().string();
        if (!name.ends_with(".ecs") || path.extension() != ".json") return fail("Expected a .ecs.json asset");
        name.resize(name.size() - 4);
        auto bytes = generate(graph, fields, name, catalog);
        if (!bytes) return fail(bytes.error());
        if (bytes->size() > 1024 * 1024)
            return fail("Generated code exceeds 1 MiB. Extract a subgraph before saving.");
        ProjectChange result;
        result.path = path.parent_path() / (name + (graph.library() ? ".graph.hpp" : "System.hpp"));
        result.after = std::move(*bytes);
        std::error_code ec;
        if (std::filesystem::exists(path.parent_path() / (name + (graph.library() ? "System.hpp" : ".graph.hpp")),
                                    ec) ||
            ec)
            return fail("Create a new graph to switch between system and subgraph");
        if (!std::filesystem::exists(result.path, ec) && !ec)
            result.kind = ProjectChange::Kind::Create;
        else {
            if (ec || std::filesystem::is_symlink(result.path, ec) || ec ||
                std::filesystem::file_size(result.path, ec) > 1024 * 1024 || ec)
                return fail("Unsafe system path");
            auto old = read(result.path);
            if (!old) return fail(old.error());
            if (old->size() > 1024 * 1024) return fail("Oversized generated system");
            auto newline = old->find('\n');
            if (newline == std::string::npos ||
                old->substr(0, newline) != "// Generated ECS graph " + name + " " +
                                               AssetFingerprint::hash(std::string_view(*old).substr(newline + 1)))
                return fail("System header was edited outside the graph. Back it up "
                            "before replacing it.");
            result.before = std::move(*old);
        }
        return result;
    }
};
} // namespace Editor::Behavior
