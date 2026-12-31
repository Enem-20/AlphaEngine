#pragma once

#include "LivePanelSources.hpp"
#include <set>
#include <Alpha/Engine/SaveFile.hpp>

namespace Editor {
struct LiveSources {
    static bool scriptsChanged(const std::filesystem::path& root, const std::filesystem::path& build,
                               const auto& scenes) {
        using Alpha::Engine::readDocumentFile;
        std::set<std::string_view> checked;
        for (const auto& scene : scenes)
            for (const auto& obj : scene.objects)
                for (const auto& component : obj.components) {
                    if (!component.type.starts_with("Lua/") || !checked.insert(component.type).second)
                        continue;
                    const auto path = component.type.substr(4);
                    auto source = readDocumentFile(root / "src/scripts/lua" / path);
                    auto asset = readDocumentFile(build / "bin/assets" / path);
                    if (!source || !asset || *asset != *source)
                        return true;
                }
        return false;
    }
    static Alpha::Engine::Result<unsigned> apply(const std::filesystem::path& root, std::string_view changed,
                                                  auto& play, auto& runtime, float dt) {
        using namespace Alpha::Engine;
        if (changed.starts_with("assets/ui/")) {
            std::vector<std::pair<std::string, std::string>> panels;
            auto status = LivePanelSources::visit(root, changed, [&](auto name, auto text) -> Status {
                panels.emplace_back(name, text);
                return {};
            });
            if (!status) return fail(status.error());
            if (panels.empty()) return 0;
            return play.reloadPanels(runtime, panels);
        }
        namespace fs = std::filesystem;
        std::error_code ec;
        const auto project = fs::canonical(root, ec);
        if (ec) return fail(ec.message());
        const auto path = project / fs::path(std::u8string(changed.begin(), changed.end()));
        if (!changed.starts_with("src/") || path.lexically_normal() != path || fs::canonical(path, ec) != path ||
            ec || !fs::is_regular_file(path, ec)) return fail("Source file missing or moved");
        auto text = readDocumentFile(path);
        if (!text) return fail(text.error());
        return play.reloadSource(runtime, changed, *text, dt);
    }
};
}
