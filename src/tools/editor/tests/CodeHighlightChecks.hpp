#pragma once
#include "CodeHighlight.hpp"
#include "CodeDiagnostics.hpp"
#include "SymbolNavigation.hpp"

namespace Editor {
inline Status checkCodeHighlight() {
    using namespace Palette;
    CodeHighlight paint;
    const std::array tokens{
        SemanticToken{0, 2, SemanticKind::Namespace}, SemanticToken{3, 5, SemanticKind::Parameter},
        SemanticToken{6, 9, SemanticKind::Function}, SemanticToken{9, 14, SemanticKind::String}};
    paint.begin(semanticRange(tokens, 3, 14));
    paint.link(10, 13, false);
    using Part = std::tuple<int, std::string_view, unsigned>;
    std::vector<Part> parts;
    auto collect = [&](int column, auto value, unsigned color) { parts.emplace_back(column, value, color); };
    paint.paint(3, 1, "я.run\"btn\"", codeText, collect);
    if (parts != std::vector<Part>{{1, "я", codeParameter}, {2, ".", codeText}, {3, "run", codeFunction},
                                   {6, "\"", codeString}, {7, "btn", codeReference}, {10, "\"", codeString}})
        return fail("Overlapping symbol and semantic ranges broke UTF-8 columns");
    parts.clear();
    paint.begin({});
    paint.link(0, 6, true);
    paint.paint(2, 0, "name", codeString, collect);
    paint.paint(7, 8, "run", codeText, collect);
    if (parts != std::vector<Part>{{0, "name", codeType}, {8, "run", codeText}} ||
        walnut.resolve(codeParameter) != darkSyntax.front())
        return fail("Clipped definition or stale semantic color");
    CodeDocument doc;
    doc.install("test.ui.json", R"({"type":"Label","text":"э🐈","fontSize":"bad"})");
    CodeDiagnostics check;
    check.update(doc, true);
    const auto at = doc.text.find("\"bad\"");
    if (check.row() != 0 || check.column() != lspPosition(doc.text, at).character ||
        check.message().find("fontSize") == std::string::npos) return fail("JSON issue location or field mismatch");
    doc.move(at);
    doc.move(at + 5, true);
    doc.replace("12");
    check.update(doc, true);
    if (!check.message().empty()) return fail("Stale JSON issue after correction");
    doc.install("test.ui.json", R"({"type":"Label","fontS)");
    doc.move(doc.text.size());
    doc.suggest(true);
    if (doc.choices.empty() || doc.choices.front() != "fontSize" || !doc.hint().contains("Label.fontSize"))
        return fail("Schema completion did not reach the editor");
    doc.accept();
    if (!doc.text.ends_with("\"fontSize")) return fail("Schema completion changed the JSON prefix");
    CrossSymbols index;
    SymbolNavigation navigation(index);
    navigation.request(doc, LspAction::Definition);
    doc.move(0);
    bool stale{};
    navigation.poll(doc, [&](auto, auto, bool) { stale = true; }, [&](auto) { stale = true; });
    if (stale || navigation.pending()) return fail("A deferred lookup followed a stale cursor");
    std::vector<LspLocation> results{{"a.hpp", {}}, {"a.json", {}}};
    SymbolNavigation::merge(results, {{"a.hpp", {}}, {"a.hpp", {{1, 2}, {1, 5}}}});
    if (results.size() != 3 || results[1].range.start.line != 1)
        return fail("Merging native references removed a project link or repeated a declaration");
    return {};
}
}
