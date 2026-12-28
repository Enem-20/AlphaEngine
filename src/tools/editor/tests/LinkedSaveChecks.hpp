#pragma once

#include "LspEdits.hpp"

namespace Editor {
inline Status checkLinkedSave(const std::filesystem::path& dir) {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::create_directories(dir / "linked-save/assets/dialogues", ec);
    if (ec) return fail(ec.message());
    const auto root = fs::canonical(dir / "linked-save", ec);
    if (ec) return fail(ec.message());
    const auto a = root / "a.cpp", b = root / "b.cpp", c = root / "c.cpp";
    const std::string old = "int old;\n", renamed = "int renamed;\n", external = "int external;\n";
    const std::string bomOld = "\xef\xbb\xbfint old;\r\n", bomNew = "\xef\xbb\xbfint renamed;\r\n";
    const LspEdit pair[]{{a, {{0, 4}, {0, 7}}, "renamed"}, {b, {{0, 4}, {0, 7}}, "renamed"}};
    auto reset = [&] {
        return writeDocumentFile(a, old) && writeDocumentFile(b, bomOld) && writeDocumentFile(c, renamed);
    };
    struct Interference {
        fs::path path;
        std::size_t after;
        bool changed{};
    };
    auto interrupt = [](void* data, ProjectChangePhase phase, std::size_t count, std::size_t) {
        auto& event = *static_cast<Interference*>(data);
        if (phase == ProjectChangePhase::Write && count == event.after)
            event.changed = bool(writeDocumentFile(event.path, "int external;\n"));
    };
    fs::path failed;
    LspEdits edits;
    {
        DocumentSession session;
        if (!reset() || !session.open(a, false) || !edits.apply(session, root, pair, "old"))
            return fail("Cannot prepare linked save");
        const auto drafts = session.drafts();
        const auto revision = session.current().history().saved();
        if (!writeDocumentFile(b, external) || session.save() || session.saveAll(failed) || failed != b ||
            readDocumentFile(a) != old || readDocumentFile(b) != external || session.drafts() != drafts)
            return fail("Rename conflict partially saved documents");
        Interference race{b, 1};
        if (!writeDocumentFile(b, bomOld) || session.saveAll(failed, interrupt, &race) || !race.changed ||
            failed != b || readDocumentFile(a) != old || readDocumentFile(b) != external ||
            session.current().history().saved() != revision || session.drafts() != drafts)
            return fail("Late write conflict changed the disk or the saved revisions");
        if (!writeDocumentFile(b, bomOld) || !session.saveAll(failed) || !session.drafts().empty() ||
            readDocumentFile(a) != renamed || readDocumentFile(b) != bomNew ||
            !edits.undo(session) || !session.save() || readDocumentFile(a) != old || readDocumentFile(b) != bomOld)
            return fail("Retry or saving a linked undo failed");
    }
    {
        DocumentSession session;
        if (!reset() || !session.open(a, false)) return fail("Cannot prepare linked discard");
        auto& doc = session.current();
        doc.move(doc.text.size());
        doc.replace("// earlier");
        if (!edits.apply(session, root, pair, "old")) return fail("Cannot rename a draft");
        doc.replace(" later");
        if (!session.open(b, false)) return fail("Cannot open rename peer");
        const auto drafts = session.drafts();
        if (session.reload() || session.drafts() != drafts)
            return fail("Discard overwrote an unrelated later change");
        if (!session.open(a, false) || !edits.undo(session) || !session.open(b, false) || !session.reload() ||
            doc.dirty() || !session.draft(a) || session.draft(a)->text != old + "// earlier" ||
            !edits.undo(session, true) || !writeDocumentFile(b, external) || !session.reload() ||
            doc.text != external || !session.draft(a) || session.draft(a)->text != old + "// earlier")
            return fail("Discard failed to keep the earlier draft or load external edits");
    }
    {
        DocumentSession session;
        const LspEdit chain[]{{b, {{0, 4}, {0, 11}}, "next"}, {c, {{0, 4}, {0, 11}}, "next"}};
        if (!reset() || !session.open(a, false) || !edits.apply(session, root, pair, "old") ||
            !edits.apply(session, root, chain, "renamed") || !session.save() || !session.drafts().empty() ||
            readDocumentFile(a) != renamed || readDocumentFile(b) != "\xef\xbb\xbfint next;\r\n" ||
            readDocumentFile(c) != "int next;\n")
            return fail("Save did not follow overlapping rename groups");
        if (!session.open(b, false)) return fail("Cannot open history pressure test");
        for (unsigned i = 0; i < 260; ++i) session.current().replace("x");
        if (!session.open(a, false)) return fail("Cannot return to rename leader");
        const auto drafts = session.drafts();
        if (edits.undo(session) || session.drafts() != drafts || session.current().text != renamed)
            return fail("Evicted peer allowed a partial undo");
    }
    {
        DocumentSession session;
        const auto en = root / "assets/dialogues/en.json", ru = root / "assets/dialogues/ru.json";
        const std::string first = R"({"characters":[{"id":"p","name":"P"}],"nodes":[{"id":"a","characterId":"p","sentences":["Hello"],"options":[]})";
        const std::string english = first + R"(,{"id":"b","characterId":"p","sentences":["Bye"],"options":[]}]})";
        auto russian = english;
        russian.replace(russian.find("Bye"), 3, "Пока");
        if (!reset() || !writeDocumentFile(root / "assets/dialogue.json",
                                         R"({"locales":["dialogues/en.json","dialogues/ru.json"]})") ||
            !writeDocumentFile(en, english) || !writeDocumentFile(ru, russian) || !session.open(c, false))
            return fail("Cannot prepare mixed save");
        auto& doc = session.current();
        doc.replace("// note\n");
        if (!session.open(ru, false)) return fail("Cannot edit translation");
        doc.move(russian.find("Hello"));
        doc.move(doc.cursor + 5, true);
        doc.replace("Привет");
        const auto translated = doc.text;
        if (!session.open(en, false)) return fail("Cannot edit dialogue");
        doc.move(first.size());
        doc.move(doc.text.size() - 2, true);
        doc.replace("");
        const auto drafts = session.drafts();
        Interference race{c, 2};
        if (session.saveAll(failed, interrupt, &race) || !race.changed || failed != c ||
            readDocumentFile(en) != english || readDocumentFile(ru) != russian || readDocumentFile(c) != external ||
            session.drafts() != drafts)
            return fail("Late conflict partially saved dialogue locales");
        if (!writeDocumentFile(c, renamed) || !session.save() || !session.draft(c) ||
            readDocumentFile(c) != renamed || readDocumentFile(en) != first + "]}")
            return fail("Dialogue save included an unrelated source file");
        const auto saved = readDocumentFile(ru);
        if (!saved || !saved->contains("Привет") || saved->contains("Пока") ||
            !edits.undo(session) || !session.save() || readDocumentFile(ru) != translated)
            return fail("A failed transaction corrupted the translated deletion history");
    }
    return {};
}
}
