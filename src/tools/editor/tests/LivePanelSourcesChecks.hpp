#pragma once

#include "LivePanelSources.hpp"

namespace Editor {
inline Alpha::Engine::Status checkLivePanelSources(const std::filesystem::path& scratchRoot) {
    namespace fs = std::filesystem;
    using namespace Alpha::Engine;
    const auto root = scratchRoot / "panels";
    constexpr auto style = "assets/ui/styles/Day.style.json";
    constexpr auto first = "assets/ui/Main.ui.json";
    constexpr auto second = "assets/ui/sub/Options.ui.json";
    constexpr auto referenced = R"({"$style":"ui/styles/Day.style.json","title":{"role":"Title"}})";
    std::error_code ec;
    fs::create_directories((root / style).parent_path(), ec);
    if (ec) return fail(ec.message());
    fs::create_directories((root / second).parent_path(), ec);
    if (ec) return fail(ec.message());
    for (const auto& [path, data] : std::initializer_list<std::pair<const char*, const char*>>{
        {style, R"({"name":"Day","roles":{"Title":{"color":"#abcdefff"}}})"},
        {first, referenced}, {second, referenced},
        {"assets/ui/Inline.ui.json", R"({"$style":{"name":"Inline","roles":{}}})"},
        {"assets/ui/Other.ui.json", R"({"$style":"ui/styles/Other.style.json"})"},
        {"assets/ui/Bad.ui.json", R"({"$style":)"},
        {"assets/ui/Ignore.json", referenced}})
        if (auto s = writeDocumentFile(root / path, data); !s) return s;

    std::vector<std::string> seen;
    auto publish = [&](std::string_view path, std::string_view code) -> Status {
        auto doc = Alpha::Json::Codec{}.parse(code);
        if (!doc || !doc->find("$style") || !doc->find("$style")->getIf<Alpha::Json::Object>() ||
            !code.contains("#abcdefff")) return fail("Unresolved style in Play");
        seen.emplace_back(path);
        return {};
    };
    if (auto s = LivePanelSources::visit(root, first, publish); !s) return s;
    if (seen != std::vector<std::string>{first}) return fail("Panel edit reloaded unrelated sources");
    seen.clear();
    if (auto s = LivePanelSources::visit(root, style, publish); !s) return s;
    if (seen != std::vector<std::string>{first, second} || readDocumentFile(root / first) != referenced)
        return fail("Play did not isolate linked UI style dependents");
    unsigned calls{};
    if (LivePanelSources::visit(root, style, [&](auto, auto) -> Status {
            ++calls;
            return fail("Play rejected the panel");
        }) || calls != 1)
        return fail("Play ignored a failed UI reload");
    seen.clear();
    if (LivePanelSources::visit(root, "assets/ui/sub/../Main.ui.json", publish) || !seen.empty())
        return fail("Unsafe panel path reached Play");
    if (auto s = writeDocumentFile(root / style, "{}"); !s) return s;
    if (LivePanelSources::visit(root, style, publish) || LivePanelSources::visit(root, first, publish) || !seen.empty())
        return fail("Invalid UI style reached Play");
    return {};
}
}
