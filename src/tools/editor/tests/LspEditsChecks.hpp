#pragma once

#include "LspEdits.hpp"
#include "CodeInlays.hpp"

namespace Editor {
inline Status checkReflectionHints() {
    CodeDocument doc;
    auto type = [&](std::string source) {
        doc.install("sample.cpp", std::move(source));
        doc.move(doc.text.size());
    };
    for (auto text : {"std::meta::identifier_", "meta::identifier_", "identifier_"}) {
        type(text);
        doc.suggest();
        if (doc.choices.size() != 1 || doc.choices.front() != "identifier_of" ||
            doc.hint() != "std::meta::identifier_of(entity)" || codeHelp(doc.hint()).empty())
            return fail("Missing C++26 identifier completion");
        doc.accept();
        if (!doc.text.ends_with("identifier_of") || codeHelp(doc.hint()).empty())
            return fail("Reflection completion lost the qualified name");
    }
    type("std::meta::");
    doc.suggest();
    auto offers = [&](std::string_view name) {
        return std::ranges::any_of(doc.choices, [&](const auto& choice) { return choice == name; });
    };
    if (!offers("members_of") || offers("current") || offers("draw"))
        return fail("Reflection completion mixed different scopes");
    type("std::meta::access_context::unpr");
    doc.suggest();
    if (doc.choices.size() != 1 || doc.choices.front() != "unprivileged" || codeHelp(doc.hint()).empty())
        return fail("Missing access context completion");
    for (auto op : {"^^", "[:", ":]"}) {
        type(op);
        std::size_t index{};
        if (doc.token(index, doc.text.size()) != Palette::codeKeyword || index != 2 || codeHelp(doc.hint()).empty())
            return fail("Reflection operator lost its highlighting or help");
    }
    type("template for (");
    if (codeHelp(doc.hint()).empty()) return fail("Missing expansion statement help");
    type("/*🐈*/ item.am");
    doc.suggest(true);
    doc.suggestions({{"amount", "float", LspRange{{0, 12}, {0, 14}}}});
    if (doc.hint() != "float") return fail("Missing semantic completion detail");
    doc.accept();
    if (doc.text != "/*🐈*/ item.amount") return fail("Bad UTF-16 completion range");
    doc.undo();
    if (doc.text != "/*🐈*/ item.am") return fail("Semantic completion undo failed");
    type("/*🐈*/ std::vec");
    doc.suggest(true);
    CodeSuggestion suggestion{"vector", "Auto import", LspRange{{0, 12}, {0, 15}},
                              {LspEdit{{}, {}, "#include <vector>\r\n"}}};
    doc.suggestions({suggestion});
    doc.accept();
    if (doc.text != "#include <vector>\n/*🐈*/ std::vector" || doc.cursor != doc.text.size())
        return fail("Auto import and completion did not preserve UTF-8 offsets");
    doc.undo();
    if (doc.text != "/*🐈*/ std::vec") return fail("Auto import was not one undo operation");
    doc.move(doc.text.size());
    doc.suggest(true);
    suggestion.imports.front().range = {{0, 13}, {0, 14}};
    doc.suggestions({suggestion});
    doc.accept();
    if (doc.text != "/*🐈*/ std::vec") return fail("Overlapping import edits partially changed a file");
    type("/*🐈*/ auto key = 42;");
    CodeInlays hints;
    const TypeHint inferred[]{{{0, 15}, ": int"}, {{1, 0}, "invalid"}};
    hints.receive(doc, inferred);
    if (hints.line(0) != "key: int" || !hints.line(1).empty())
        return fail("Inlay hints used the wrong UTF-16 positions");
    for (auto file : {"sample.slang", "sample.lua"}) {
        doc.install(file, "^^");
        doc.move(2);
        std::size_t index{};
        if (doc.token(index, 2) == Palette::codeKeyword || !doc.hint().empty())
            return fail("C++26 operators leaked into another language");
    }
    return {};
}

inline Status checkLspEdits(const std::filesystem::path& dir) {
    namespace fs = std::filesystem;
    if (auto status = checkReflectionHints(); !status) return status;
    std::error_code ec;
    fs::create_directories(dir / "lsp-edits/src", ec);
    if (ec) return fail("Cannot prepare code rename test");
    const auto root = fs::canonical(dir / "lsp-edits", ec);
    if (ec) return fail("Cannot locate code rename project");
    const auto cpp = root / "src/a.cpp", lua = root / "src/b.lua", slang = root / "src/c.slang";
    const std::string first = "int old;\n// 😀 old + old\n";
    const std::string second = "\xef\xbb\xbflocal old = 1\r\n";
    const std::string third = "float old;\n";
    if (!writeDocumentFile(cpp, first) || !writeDocumentFile(lua, second) || !writeDocumentFile(slang, third))
        return fail("Cannot write code rename sources");
    DocumentSession session;
    LspEdits model;
    if (!session.open(lua, false)) return fail("Cannot open Lua rename draft");
    session.current().move(session.current().text.size());
    session.current().replace("old()\n");
    if (!session.open(cpp, false)) return fail("Cannot open C++ rename draft");
    auto& doc = session.current();
    doc.move(doc.text.size());
    doc.replace("// keep\n");
    doc.move(4);
    doc.move(7, true);
    const auto prior = doc.history().head();
    const auto initial = session.drafts();
    const LspEdit firstEdit{cpp, {{0, 4}, {0, 7}}, "longer"};
    auto rejected = [&](LspEdit bad) {
        const LspEdit edits[]{firstEdit, std::move(bad)};
        return !model.apply(session, root, edits, "old") && session.drafts() == initial &&
               doc.history().head() == prior;
    };
    if (!rejected({lua, {{0, 0}, {0, 3}}, "wrong"}) || !rejected({slang, {{4, 0}, {4, 1}}, "wrong"}) ||
        !rejected({cpp, {{1, 4}, {1, 8}}, "split"}) || !rejected({cpp, {{0, 5}, {0, 7}}, "overlap"}) ||
        !rejected({cpp, {{1, 9}, {1, 6}}, "reverse"}) || !rejected({lua, {{1, 0}, {1, 3}}, std::string(1, '\0')}))
        return fail("Invalid workspace edit changed open files");
    const auto outside = root.parent_path() / "outside-lsp.cpp";
    if (!writeDocumentFile(outside, first) || !rejected({outside, firstEdit.range, "outside"}))
        return fail("Workspace rename escaped its project");
    if (!writeDocumentFile(lua, "external") || !rejected({lua, {{0, 6}, {0, 9}}, "longer"}) ||
        !writeDocumentFile(lua, second))
        return fail("Workspace rename accepted stale files");
    const LspEdit edits[]{{cpp, {{1, 12}, {1, 15}}, "longer"},
                          {lua, {{1, 0}, {1, 3}}, "longer"},
                          firstEdit,
                          {"src/c.slang", {{0, 6}, {0, 9}}, "longer"},
                          {cpp, {{1, 6}, {1, 9}}, "longer"},
                          {lua, {{0, 6}, {0, 9}}, "longer"}};
    const auto revision = session.draftsRevision();
    if (auto status = model.apply(session, root, edits, "old"); !status) return status;
    const auto changed = doc.history().head();
    const auto renamed = session.drafts();
    unsigned drafts{};
    session.eachDraft([&](const CodeDocument& other) { drafts += other.path != cpp; });
    if (revision == session.draftsRevision() || drafts != 2 || doc.path != cpp || doc.selection() != "longer" ||
        doc.text != "int longer;\n// 😀 longer + longer\n// keep\n" || !session.draft(lua) ||
        session.draft(lua)->text != "local longer = 1\nlonger()\n" || !session.draft(slang) ||
        session.draft(slang)->text != "float longer;\n" || readDocumentFile(cpp) != first ||
        readDocumentFile(lua) != second || readDocumentFile(slang) != third)
        return fail("Workspace rename lost drafts, focus, file contents or UTF-16 offsets");
    if (!model.undo(session) || session.drafts() != initial || doc.selection() != "old" ||
        !model.undo(session, true) || session.drafts() != renamed)
        return fail("Workspace rename undo and redo did not preserve drafts");
    if (!session.open(lua, false)) return fail("Cannot open a linked document");
    doc.move(doc.text.size());
    doc.replace("-- later");
    if (!session.open(cpp, false)) return fail("Cannot return to the rename source");
    const auto conflict = session.drafts();
    if (model.undo(session) || session.drafts() != conflict)
        return fail("Workspace undo overwrote a newer edit in another file");
    if (!session.open(lua, false) || !model.undo(session) || session.drafts() != renamed || !model.undo(session) ||
        session.drafts() != initial || !model.undo(session, true) || !session.open(cpp, false) || !session.save() ||
        readDocumentFile(lua) != "\xef\xbb\xbflocal longer = 1\r\nlonger()\r\n" || !session.drafts().empty())
        return fail("Workspace undo from a peer or linked save failed");
    fs::path failed;
    if (!session.saveAll(failed) || !session.drafts().empty() ||
        readDocumentFile(lua) != "\xef\xbb\xbflocal longer = 1\r\nlonger()\r\n" ||
        readDocumentFile(slang) != "float longer;\n")
        return fail("Save All lost original line endings or an unopened document");
    for (unsigned i = 0; i < 10; ++i) {
        auto file = root / "src" / (std::to_string(i) + ".hpp");
        if (!writeDocumentFile(file, "int x;") || !session.open(file, false)) return fail("Cannot cycle rename tabs");
    }
    if (!session.open(cpp, false)) return fail("Cannot reopen the saved source");
    doc.move(doc.text.size());
    doc.replace("// local\n");
    if (!model.checkout(session, prior) || doc.text != initial.at(cpp) || !session.draft(lua) ||
        session.draft(lua)->text != initial.at(lua) || !session.draft(slang) || session.draft(slang)->text != third ||
        !model.checkout(session, changed) || !session.drafts().empty())
        return fail("A saved workspace rename was lost during history navigation");
    if (!session.open(lua, false) || !session.reload() || !session.open(cpp, false) || !model.undo(session) ||
        doc.text != initial.at(cpp) || !session.draft(lua) || session.draft(lua)->text != initial.at(lua) ||
        !session.draft(slang) || session.draft(slang)->text != third || !model.undo(session, true) ||
        !session.drafts().empty())
        return fail("Reloading an unchanged peer broke linked undo or redo");
    return {};
}
}
