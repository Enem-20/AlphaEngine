#pragma once

#include "CodeSearch.hpp"

namespace Editor {
inline Status checkCodeUndo() {
    CodeDocument doc;
    auto replace = [&](std::string query, std::string value, bool regex = false) {
        CodeSearch search;
        doc.move(0);
        search.open(doc, EditorCommand::Replace);
        auto press = [&](Key key, KeyModifier mod = {}) { return search.handle(doc, {{key, mod}, {}}, nullptr); };
        auto type = [&](std::string text) { return search.handle(doc, {{}, std::move(text)}, nullptr); };
        if (regex && !press(Key::R, KeyModifier::Alt)) return false;
        if (!type(std::move(query)) || !press(Key::Tab) || (!value.empty() && !type(std::move(value))) ||
            !press(Key::Enter, KeyModifier::Control)) return false;
        return !press(Key::Z, KeyModifier::Control) && !search.active();
    };

    const std::string gap(128 * 1024 - 6, ' ');
    const std::string original = "abc" + gap + "abc";
    const std::string equal = "def" + gap + "def";
    doc.install("sparse.cpp", original);
    const auto base = doc.history().head();
    if (!replace("abc", "def") || doc.text != equal || doc.history().size() != 2 ||
        !doc.history().retainedBytes() || doc.history().retainedBytes() > 4096)
        return fail("Replace All retained the unchanged 128 KiB gap");
    const auto branch = doc.history().head();
    doc.undo();
    if (doc.text != original || doc.history().head() != base) return fail("Sparse undo lost original bytes");
    const std::string longer = "longer" + gap + "longer";
    if (!replace("abc", "longer") || doc.text != longer || doc.history().retainedBytes() > 4096)
        return fail("Resized sparse replacements lost offsets");
    const auto resized = doc.history().head();
    doc.checkout(branch);
    if (doc.text != equal) return fail("Sparse history branch replay failed");
    doc.checkout(resized);
    if (doc.text != longer) return fail("Resized history branch replay failed");
    doc.undo();
    doc.undo(true);
    if (doc.text != longer) return fail("Sparse redo chose a different branch");
    if (!replace("longer", "") || doc.text != gap) return fail("Sparse delete failed");
    doc.undo();
    if (doc.text != longer) return fail("Undo lost deleted text");

    const std::string dense(20480, 'x');
    doc.install("dense.cpp", dense);
    if (!replace("x", "yy") || doc.text != std::string(2 * dense.size(), 'y') ||
        doc.history().retainedBytes() > 8 * dense.size())
        return fail("Dense replacement was truncated or retained one run per match");
    doc.undo();
    if (doc.text != dense) return fail("Dense undo failed");

    const std::string line = "x " + std::string(64, ' ') + "x";
    doc.install("zero.cpp", line);
    if (!replace("(?=x)|$", "!", true) || doc.text != "!x " + std::string(64, ' ') + "!x!")
        return fail("Zero-width regex insertion failed");
    const auto inserted = doc.text;
    doc.undo();
    if (doc.text != line) return fail("Zero-width regex undo failed");
    doc.undo(true);
    if (doc.text != inserted) return fail("Zero-width regex redo failed");
    CodeSearch find;
    find.open(doc, EditorCommand::Find);
    find.handle(doc, {{}, "x"}, nullptr);
    if (!find.handle(doc, {{Key::Z, KeyModifier::Control}, {}}, nullptr) || !find.active() || doc.text != inserted)
        return fail("Search field undo reached the document");
    doc.install("captures.cpp", "яx");
    if (!replace("(?=(.))", "$1!", true) || doc.text != "я!яx!x")
        return fail("Zero-width captures lost UTF-8 match positions");
    doc.undo();
    if (doc.text != "яx") return fail("Undo split a UTF-8 character");

    doc.install("equal.cpp", "abc");
    doc.move(3, true);
    doc.replace("xyz");
    if (!doc.dirty()) return fail("Missed same-size edit");
    doc.move(0);
    doc.move(3, true);
    doc.replace("abc");
    if (doc.dirty()) return fail("Restoring original text kept the dirty marker");
    doc.undo();
    if (!doc.dirty()) return fail("Undo did not update the dirty marker");
    doc.acceptSaved("xyz");
    if (doc.dirty()) return fail("Saving a same-size edit kept the dirty marker");
    doc.move(3);
    doc.replace("!");
    const auto draft = doc.history().head();
    doc.readOnly = true;
    doc.undo();
    doc.replace("?");
    doc.newline();
    doc.indent(false);
    doc.choices = {"replacement"};
    doc.accept();
    doc.suggest(true);
    doc.move(0);
    doc.move(3, true);
    if (doc.text != "xyz!" || doc.history().head() != draft || !doc.dirty() || !doc.choices.empty() ||
        doc.selection() != "xyz")
        return fail("A read-only code document lost the draft, history or selection");
    doc.readOnly = false;
    doc.undo();
    doc.readOnly = true;
    doc.undo(true);
    if (doc.text != "xyz") return fail("Redo changed a read-only document");

    UndoTree<TextChange, 256, 4096> tree;
    for (int i = 0; i < 30; ++i) {
        tree.append("paste", {0, {}, std::string(700, 'a')});
        if (!tree.retainedBytes() || tree.retainedBytes() > 4096) return fail("History exceeded its byte budget");
    }
    if (tree.size() >= 31 || tree.saved()) return fail("History kept a pruned saved revision");
    const auto prior = tree.head();
    tree.append("oversized paste", {0, {}, std::string(8192, 'b')});
    const auto latest = tree.head();
    if (tree.size() != 2 || tree.retainedBytes() <= 4096 || tree.target(false) != prior)
        return fail("Oversized last change must remain undoable");
    auto visit = [](const TextChange&, bool) {};
    if (!tree.visit(prior, visit) || tree.target(true) != latest || !tree.visit(latest, visit))
        return fail("Cannot undo and redo the oversized change");
    tree.append("next", {0, {}, "x"});
    if (tree.retainedBytes() > 4096 || !tree.visit(latest, visit) ||
        tree.current().retainedBytes() > TextChange{}.retainedBytes())
        return fail("Pruned history retained the oversized buffer");
    return {};
}
}
