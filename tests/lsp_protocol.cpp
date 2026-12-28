#include "Check.hpp"
#include "../src/tools/editor/code/LspProtocol.hpp"
#include <array>

namespace {
using namespace Editor;
using namespace Editor::Lsp;

void positions() {
    const std::string text = "x\xc3\xa9\xf0\x9f\x90\x88\r\nz\n";
    CHECK(lspPosition(text, 3) == LspPosition{0, 2});
    CHECK(lspPosition(text, 7) == LspPosition{0, 4});
    CHECK(lspPosition(text, 9) == LspPosition{1, 0});
    for (auto byte : {0u, 1u, 3u, 7u, 9u, 10u, 11u}) CHECK(lspOffset(text, lspPosition(text, byte)) == byte);
    CHECK(!lspOffset(text, {0, 3}));
    CHECK(!lspOffset(text, {0, 5}));
    CHECK(!lspOffset(text, {1, 2}));
    CHECK(!lspOffset(text, {3, 0}));
    CHECK(lspOffset("", {0, 0}) == 0);
    CHECK(number(-1) == -1 && number("1") == -1 && number(2147483648LL) == -1);
}

void changes() {
    auto apply = [](std::string source, const std::string& target) {
        auto edit = change(source, target);
        auto byte = [&](const char* key) {
            auto& point = field(edit.at("range"), key);
            auto at = lspOffset(source, {unsigned(number(field(point, "line"))),
                                         unsigned(number(field(point, "character")))});
            CHECK(at);
            return *at;
        };
        const auto start = byte("start"), end = byte("end");
        CHECK(start <= end);
        auto text = str(edit.at("text"));
        CHECK(source.replace(start, end - start, text) == target);
        return text.size();
    };
    const std::array<std::string, 9> samples{"", "a", "a\n", "\r\n", "a\r\nb", "a\nb", "é🐈\n", "ê🐉\n", "😀я"};
    for (const auto& from : samples)
        for (const auto& to : samples)
            apply(from, to);
    CHECK(apply("a🐈b", "a🐉b") == 4);
    CHECK(apply("aÁb", "aāb") == 2);
    const std::string tail(1024 * 1024, 'a');
    CHECK(apply("😀\n😀a" + tail, "😀\n😀b" + tail) == 1);
    CHECK(apply(tail, tail + "x") == 1);
}

const Object span{{"start", position({1, 2})}, {"end", position({1, 5})}};
const Object reversed{{"start", position({2, 0})}, {"end", position({1, 0})}};

void navigation(const std::filesystem::path& file) {
    const auto name = uri(file);
    CHECK(name.starts_with("file:///") && name.ends_with("/A%20%23%25%C3%A9.cpp"));
    CHECK(path(name) == file);
    for (auto suffix : {"%", "%GG", "%00", "%2f", "%5C", "%0A", "%FF", "%C0%AF", "%ED%A0%80"})
        CHECK(path(name + suffix).empty());
    CHECK(path("file://remote/file.cpp").empty() && path("https://example.org/").empty());
    CHECK(path("file:////host/file.cpp").empty());
    auto links = locations(Array{Object{{"targetUri", name}, {"targetSelectionRange", span}},
                                 Object{{"uri", name}, {"range", reversed}}});
    CHECK(links.size() == 1 && links[0].path == file && links[0].range.start == LspPosition{1, 2});
    CHECK(locations(Object{{"uri", name}, {"range", span}}).size() == 1);
    CHECK(locations(Object{{"uri", name}, {"range", Object{{"start", position({0, 0})}}}}).empty());

    Object row{{"uri", name}, {"range", span}, {"extra", Array{Object{{"text", "\"[],\\}["}}}}};
    auto packet = MUST(Codec{}.serialize(Object{{"jsonrpc", "2.0"}, {"id", 9}, {"result", Array(5000, row)}}));
    auto streamed = locationBatches(packet, 9);
    CHECK(streamed && streamed->size() == 5000 && streamed->back().path == file);
    CHECK(!locationBatches(packet, 8));
    auto invalid = packet;
    invalid.insert(invalid.rfind(']'), ",");
    CHECK(!locationBatches(invalid, 9));
    invalid = packet;
    invalid.erase(invalid.rfind('}'));
    CHECK(!locationBatches(invalid, 9));
    invalid = packet;
    invalid[invalid.rfind('{')] = '[';
    CHECK(!locationBatches(invalid, 9));
    CHECK(locations(field(MUST(Codec{}.parse(packet)), "result")).size() == 5000);
}

void hints() {
    const Object warning{{"message", "warning"}, {"range", span}, {"severity", 2}};
    auto diagnostics =
        issues(Array{warning, Object{{"range", span}, {"message", "error"}}, Object{{"range", reversed}}});
    CHECK(diagnostics.size() == 2 && diagnostics[0].warning && diagnostics[0].message == "warning");
    CHECK(!diagnostics[1].warning && diagnostics[1].range.end == LspPosition{1, 5});
    CHECK(issues(Array(270, warning)).size() == 256);
    const Object doc{{"kind", "markdown"}, {"value", "first\r\nsecond"}};
    CHECK(help(Object{{"contents", Array{"label", doc}}}, false) == "label\nfirst\nsecond");
    const std::string prefix(2047, 'x');
    CHECK(help(Object{{"contents", prefix + "\xc3\xa9"}}, false) == prefix);
    CHECK(help(Object{{"contents", Array{prefix, "more"}}}, false).size() <= 2048);
    const Array overloads{Object{{"label", "f()"}}, Object{{"label", "f(x)"}, {"documentation", doc}}};
    CHECK(help(Object{{"activeSignature", 1}, {"signatures", overloads}}, true) == "f(x)\nfirst\nsecond");
    CHECK(help(nullptr, true).empty() && help(nullptr, false).empty());

    const Object edit{{"newText", "item"}, {"replace", span}, {"insert", span}};
    const Array items{Object{{"label", "label"}, {"textEdit", edit}, {"detail", "int"}},
                      Object{{"label", "snippet"}, {"insertTextFormat", 2}},
                      Object{{"label", "extra"}, {"additionalTextEdits", Array{edit}}},
                      Object{{"label", "bad"}, {"textEdit", Object{{"range", reversed}}}},
                      Object{{"insertText", "word"}, {"label", "fallback"}}};
    auto choices = completions(Object{{"items", items}});
    CHECK(choices.size() == 2 && choices[0].text == "item" && choices[0].detail == "int");
    CHECK(choices[0].range && choices[0].range->end == LspPosition{1, 5});
    CHECK(choices[1].text == "word" && !choices[1].range);
    Array many(200, Object{{"label", "name"}});
    CHECK(completions(many).size() == 1);
    for (int i = 0; i < 200; ++i) many.emplace_back(Object{{"label", "symbol" + std::to_string(i)}});
    CHECK(completions(many).size() == 192);
    CHECK(completions(many, "symbol199").empty());
    CHECK(completions(many, "symbol19").size() == 10);
}

void workspaceEdits(const std::filesystem::path& file) {
    const auto name = uri(file);
    const Versions versions{{file, 4}};
    const Object change{{"range", span}, {"newText", "abc"}};
    const Object changes{{name, Array{change}}};
    auto document = [&](Value version) {
        return Object{{"textDocument", Object{{"uri", name}, {"version", std::move(version)}}},
                      {"edits", Array{change}}};
    };
    auto result = edits(Object{{"documentChanges", Array{document(4)}}}, versions);
    CHECK(result.size() == 1 && result[0].text == "abc" && result[0].path == file);
    CHECK(edits(Object{{"changes", changes}}, {}).size() == 1);
    CHECK(edits(Object{{"documentChanges", Array{document(nullptr)}}}, {}).size() == 1);
    for (const auto& invalid : {document(3), document("4"), Object{{"kind", "delete"}, {"uri", name}}})
        CHECK(edits(Object{{"documentChanges", Array{document(4), invalid}}}, versions).empty());
    CHECK(edits(Object{{"documentChanges", Array{document(4)}}, {"changes", changes}}, versions).empty());
    CHECK(edits(Object{{"changes", Object{{name, Array{change, Object{{"range", reversed}, {"newText", "x"}}}}}}}, {})
              .empty());
    CHECK(edits(Object{{"error", Object{{"code", -32602}, {"message", "Bad params"}}}}, versions).empty());
}
}

int main() {
    const auto file = std::filesystem::current_path() / u8"A #%\u00e9.cpp";
    positions();
    changes();
    navigation(file);
    hints();
    workspaceEdits(file);
}
