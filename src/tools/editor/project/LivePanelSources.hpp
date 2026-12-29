#pragma once

#include "ProjectFileIndex.hpp"
#include "StyleAssets.hpp"

namespace Editor {
// Play receives the same inlined sheet as preview, but always from saved files.
// A panel edit is a direct lookup; only a sheet edit scans the UI directory.
struct LivePanelSources {
    static Alpha::Engine::Status visit(const std::filesystem::path& root, std::string_view changed,
                                       auto&& publish) {
        namespace fs = std::filesystem;
        using namespace Alpha::Engine;
        const bool sheet = changed.ends_with(".style.json");
        if (!changed.starts_with("assets/ui/") || !(sheet || changed.ends_with(".ui.json")) ||
            changed.contains('\0') || changed.contains('\\'))
            return fail("Invalid UI source path");
        std::error_code ec;
        const auto project = fs::canonical(root, ec);
        if (ec) return fail("Cannot open UI project: " + ec.message());
        const auto file = project / fs::path(std::u8string(changed.begin(), changed.end()));
        if (file.lexically_normal() != file || fs::canonical(file, ec) != file || ec || !fs::is_regular_file(file, ec))
            return fail("Missing or unsafe UI source: " + std::string(changed));

        StyleAssets styles;
        styles.scan(project / "assets");
        const auto styleKey = sheet ? changed.substr(std::string_view("assets/").size()) : std::string_view{};
        auto panel = [&](const fs::path& path, std::string_view name) -> Status {
            auto source = readDocumentFile(path);
            if (!source) return fail(source.error());
            auto resolved = styles.resolve(*source, styleKey);
            if (!resolved) return fail(std::string(name) + ": " + resolved.error());
            if (sheet && resolved->layout.empty()) return {};
            return publish(name, std::string_view(resolved->text(*source)));
        };
        if (!sheet) return panel(file, changed);

        ProjectFileIndex index;
        if (auto status = index.update(project / "assets/ui", {}); !status) return status;
        Status result;
        index.each([&](const ProjectFileIndex::Entry& entry) {
            if (entry.label.ends_with(".ui.json"))
                result = panel(entry.path, "assets/ui/" + entry.label);
            return bool(result);
        });
        return result;
    }
};
}
