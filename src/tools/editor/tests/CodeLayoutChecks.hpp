#pragma once
#include "CodeLayout.hpp"

namespace Editor {
inline Status checkCodeLayout() {
    CodeDocument d;
    CodeLayout layout;
    d.install("layout.cpp", "αb\tcd\n0123456789 long text\nlast\n");
    auto matches = [&] {
        auto& rows = layout.layout(d, 7);
        CodeDocument fresh;
        fresh.install(d.path, d.text);
        CodeLayout expected;
        if (rows != expected.layout(fresh, 7) || d.maxColumns() != fresh.maxColumns() ||
            d.lineCount() != fresh.lineCount()) return false;
        int line = 0, column = 0;
        std::size_t start{};
        for (std::size_t i = 0;; i = d.next(i)) {
            if (d.row(i) != line || d.column(i) != column || d.lineStart(line) != start ||
                d.atColumn(start, column) != i) return false;
            if (i == d.text.size()) break;
            if (d.text[i] == '\n') {
                ++line;
                column = 0;
                start = i + 1;
            } else column += d.text[i] == '\t' ? 4 : 1;
        }
        return true;
    };
    if (!matches()) return fail("Initial code layout mismatch");
    const auto base = d.history().head();
    d.move(2);
    d.replace("\n\tβ");
    if (!matches()) return fail("Inserted lines left stale wrapped rows");
    d.move(2);
    d.move(d.lineStart(2) + 5, true);
    d.replace("Z");
    if (!matches()) return fail("Joining lines lost tab or UTF-8 offsets");
    d.move(0);
    d.replace("12");
    if (!matches()) return fail("Column update lost subsequent row offsets");
    const auto tip = d.history().head();
    d.checkout(base);
    if (!matches()) return fail("Undo invalidation skipped layout changes");
    d.checkout(tip);
    if (!matches()) return fail("Redo invalidation skipped layout changes");
    d.replace("\n\n");
    d.undo();
    if (!matches()) return fail("Unobserved edit left stale rows");
    d.install("layout.cpp", "\"ab\tc\"\t//\td");
    auto rendered = [&](int left) {
        std::string line;
        CodeLayout::visible(d, {0, d.text.size(), 0, 0}, left, 80,
            [&](auto, auto, std::string_view text, int x, int, auto) {
                line.resize(x, ' ');
                line += text;
            });
        return line;
    };
    if (rendered(0) != "\"ab    c\"    //    d" || rendered(5) != "  c\"    //    d" ||
        d.column(d.text.size()) != 20 || d.atColumn(0, 19) != d.text.size() - 1)
        return fail("Tabs in comments and literals disagree with visual columns");
    d.install("layout.cpp", "  foo+bar\t baz");
    std::vector<std::pair<int, std::string_view>> hits, runs;
    CodeLayout::paint(d, {0, d.text.size(), 0, 0}, 1, 80,
        [&](auto begin, auto end, int x, int, auto) {
            hits.emplace_back(x, std::string_view(d.text).substr(begin, end - begin));
        },
        [&](int x, std::string_view text, auto) { runs.emplace_back(x, text); });
    if (hits != decltype(hits){{1, "foo"}, {4, "+"}, {5, "bar"}, {13, "baz"}} ||
        runs != decltype(runs){{1, "foo+bar"}, {13, "baz"}})
        return fail("Batched labels changed token hits or space and tab offsets");

    d.install("layout.json", "{\"first\":1,\n" + std::string(16000, ' ') +
        "\n\"unfinished\\\n\"k\\\"ey\"\n : {\"inner\": \"value\"}}");
    auto colors = [&] {
        return d.lexicalColor(d.text.find("ey")) == Palette::codeProperty &&
               d.lexicalColor(d.text.find("value")) == Palette::codeString &&
               d.lexicalColor(d.text.find("first")) == Palette::codeProperty &&
               d.lexicalColor(d.text.find("inner")) == Palette::codeProperty;
    };
    if (!colors()) return fail("Seeking between distant JSON lines lost key colors");
    d.move(0);
    d.replace("\n  ");
    if (!colors()) return fail("Stale JSON styles after an edit before the visible area");
    d.undo();
    if (!colors()) return fail("Stale JSON styles after undo");
    std::string minified = "[";
    for (int i = 0; i < 6500; ++i) minified += R"({"a":"b\"c"},)";
    minified += R"({"z":"last"}])";
    d.install("minified.json", std::move(minified));
    auto end = d.text.find("last");
    if (d.lexicalColor(end) != Palette::codeString) return fail("Seek in minified JSON failed");
    for (std::size_t at = 0; at < end; ++at)
        if (d.text[at] == 'a' && d.lexicalColor(at) != Palette::codeProperty)
            return fail("JSON key lost on window eviction");
    if (d.lexicalColor(3) != Palette::codeProperty || d.lexicalColor(end) != Palette::codeString)
        return fail("Backwards seek in minified JSON failed");
    return {};
}
}
