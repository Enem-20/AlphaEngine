#pragma once
#include "TextDiff.hpp"
#include "TextMergeChecks.hpp"

namespace Editor::Vcs {
inline Status checkTextDiff() {
    if (auto s=checkTextMerge(); !s) return s;
    using diff_fields::Range;
    using diff_fields::Change;
    TextDiff t;
    t.load("A\n\tx = 12, y = 3;\n", "A\n\tx = 145, y = 5;\nextra\n");
    auto row = t.changes(1);
    if (t.binary() || row.size() != 2 || !t.changes(0).empty() || !t.changes(2).empty() ||
        row[0] != Change{Range{8, 10}, Range{8, 11}} || row[1] != Change{Range{16, 17}, Range{17, 18}} ||
        t.removed() != 1 || t.added() != 2)
        return fail("Text comparison mixed fields or expanded tab columns");
    t.load("имя = true\n", "имя = false\n");
    if (t.changes(0).size() != 1 || t.changes(0)[0] != Change{Range{6, 10}, Range{6, 11}})
        return fail("UTF-8 field comparison counted bytes instead of cells");
    t.load("ab cd\r\n", "ab new cd\n");
    row = t.changes(0);
    if (row.size() != 2 || row[0] != Change{Range{3, 3}, Range{3, 7}} ||
        row[1] != Change{Range{5, 10}, Range{9, 9}})
        return fail("Missing insertion marker or CRLF difference");
    t.load("ab new cd\n", "ab cd\r\n");
    if (t.changes(0).size() != 2 || t.changes(0)[0] != Change{Range{3, 7}, Range{3, 3}})
        return fail("Text comparison reversed added and removed spans");
    std::string a(8192, ' '), b;
    for (int i = 0; i < 1000; ++i) a += "x:1,";
    b = a;
    a += "Ж\n";
    b += "Ч\n";
    t.load(a, b);
    if (t.changes(0).size() != 1 || t.changes(0)[0] != Change{Range{12192, 12193}, Range{12192, 12193}})
        return fail("Long row comparison lost a UTF-8 boundary");
    a.assign(65536, 'x');
    b = a;
    b.back() = 'y';
    t.load(a, b);
    if (t.changes(0).size() != 1 || t.changes(0)[0] != Change{Range{65535, 65536}, Range{65535, 65536}})
        return fail("A one-character change in a long identifier must not highlight the whole line");
    auto runtime = Runtime::create(Config{.workers = 1, .headless = true});
    if (!runtime) return fail(runtime.error());
    Surface ui(*runtime);
    if (auto s=checkTextMergeUi(*runtime,ui); !s) return s;
    auto draw = [&]() {
        ui.begin(nullptr);
        t.draw(ui, {0, 0, 920, 330});
        return ui.finish();
    };
    if (auto status = draw(); !status) return status;
    t.load(std::string_view("x\0a", 3), std::string_view("x\0b", 3));
    if (!t.binary() || !t.changes(0).empty()) return fail("Binary compare retained stale text markers");
    return draw();
}
} // namespace Editor::Vcs
