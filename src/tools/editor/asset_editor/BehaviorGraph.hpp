#pragma once
#include "BehaviorEmission.hpp"
#include "ProjectChanges.hpp"

namespace Editor::Behavior {
struct Compiler {
    static Result<std::string> generate(const Graph& graph, const Bindings& fields, const std::string& name) {
        auto program = Program::compile(graph, fields, name);
        if (!program) return fail(program.error());
        return Emission{*program}.generate();
    }
    static Result<ProjectChange> stage(const std::filesystem::path& path, const Graph& graph, const Bindings& fields) {
        std::string name = path.stem().string();
        if (!name.ends_with(".ecs") || path.extension() != ".json") return fail("Expected a .ecs.json asset");
        name.resize(name.size() - 4);
        auto bytes = generate(graph, fields, name);
        if (!bytes) return fail(bytes.error());
        ProjectChange result;
        result.path = path.parent_path() / (name + "System.hpp");
        result.after = std::move(*bytes);
        std::error_code ec;
        if (!std::filesystem::exists(result.path, ec) && !ec)
            result.kind = ProjectChange::Kind::Create;
        else {
            if (ec || std::filesystem::is_symlink(result.path, ec) || ec ||
                std::filesystem::file_size(result.path, ec) > 1024 * 1024 || ec)
                return fail("Unsafe system path");
            auto old = Alpha::Engine::readDocumentFile(result.path);
            if (!old) return fail(old.error());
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
