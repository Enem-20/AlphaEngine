#include "Check.hpp"
#include "../src/tools/editor/code/LspProtocol.hpp"
#include "../src/tools/editor/code/LspHighlights.hpp"
#include "../src/tools/editor/code/LspSemantic.hpp"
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

void semantics() {
    using Kind = SemanticKind;
    auto init = initialize(std::filesystem::current_path());
    const auto& caps = init.at("capabilities");
    const auto& advertised = field(field(caps, "textDocument"), "semanticTokens");
    CHECK(field(advertised, "formats") == Value(Array{"relative"}));
    CHECK(field(field(advertised, "requests"), "full") == Value(true));
    CHECK(field(field(advertised, "requests"), "range") == Value(true));
    CHECK(field(field(field(caps, "workspace"), "semanticTokens"), "refreshSupport") == Value(true));
    const Object names{{"tokenTypes", Array{"class", "other", "method", "parameter", "comment", "class"}},
                       {"tokenModifiers", Array{"static", "deprecated", "definition", "readonly", "declaration"}}};
    CHECK(!SemanticLegend::parse(Object{{"legend", names}, {"full", false}}));
    CHECK(!SemanticLegend::parse(Object{{"full", true}}));
    auto legend = SemanticLegend::parse(Object{{"legend", names}, {"full", Object{{"delta", true}}}});
    auto range = SemanticLegend::parse(Object{{"legend", names}, {"range", true}});
    CHECK(legend && legend->full() && range && !range->full());
    auto packet = SemanticPacket::parse(
        R"({"id":29,"result":{"resultId":"abc","data":[0,0,1,5,12, 0,1,2,1,0, 0,3,2,2,2, 2,1,2,3,16]}})");
    CHECK(packet && packet->id == 29);
    const auto tokens = legend->decode("é🐈.go\r\n\n имя", packet->data);
    CHECK(tokens.size() == 3);
    CHECK(tokens[0] == SemanticToken{0, 2, Kind::Type, true, true});
    CHECK(tokens[1] == SemanticToken{7, 9, Kind::Method, false, false, true});
    CHECK(tokens[2] == SemanticToken{13, 17, Kind::Parameter, false, true});
    CHECK(semanticRange(tokens, 2, 7).empty() && semanticRange(tokens, 9, 9).empty());
    CHECK(semanticRange(tokens, 1, 8).size() == 2);
    CHECK(semanticRange(tokens, 9, 14).front() == tokens[2]);
    CHECK(semanticRange(tokens, 17, 40).empty());
    CHECK(range->decode("🐈", "0,0,2,0,0").front().end == 4);
    auto multiline = range->decode("abc\n\né", "0,0,9999,4,0, 1,0,9999,4,0, 1,0,1,0,0");
    CHECK(multiline.size() == 2 && multiline.front().end == 3 && multiline.back().begin == 5);
    for (auto invalid : {"0,0,2,0", "0,0,2,0,0,", "0,0,0,0,0", "0,0,2,0,-1", "1,0,1,0,0", "0,0,1,0,0",
                         "0,1,1,0,0", "0,0,2,6,0", "0,0,2,0,0,0,1,1,2,0", "2147483648,0,1,0,0"})
        CHECK(legend->decode("🐈x", invalid).empty());
    CHECK(!SemanticPacket::parse(R"({"id":22,"result":[{"data":[]}]})"));
    CHECK(!SemanticPacket::parse(R"({"id":22,"method":"cmd","result":{"data":[]}})"));
    CHECK(legend->decode(std::string(SemanticLegend::maxSource + 1, 'a'), "0,0,1,0,0").empty());
    std::string big = R"({"id":64,"result":{"data":[0,0,1,0,0)";
    for (int i = 1; i < 20000; ++i) big += ",0,1,1,0,0";
    big += "]}}";
    auto streamed = SemanticPacket::parse(big);
    CHECK(streamed && streamed->id == 64);
    auto many = legend->decode(std::string(20000, 'x'), streamed->data);
    CHECK(many.size() == 20000 && many.back().end == 20000);
}

void retainedSemantics() {
    std::string text = "foo bar baz qux zoo";
    CodeLines lines;
    lines.ensure(text);
    LspHighlights highlights;
    std::vector<SemanticToken> tokens;
    for (unsigned i = 0; i < text.size(); i += 4)
        tokens.push_back({i, i + 3, SemanticKind::Variable, true});
    highlights.install(tokens, text.size(), lines.edit().sequence);
    auto edit = [&](std::size_t at, std::size_t remove, std::string_view value) {
        lines.replace(text, at, remove, value);
        highlights.retain(text, lines.edit());
    };
    auto check = [&](std::initializer_list<unsigned> expected) {
        auto view = highlights.view(0, text.size());
        for (unsigned at : expected) {
            CHECK(!view.empty() && view.front() == SemanticToken{at, at + 3, SemanticKind::Variable, true});
            view.skipTo(at + 3);
        }
        CHECK(view.empty());
    };
    edit(4, 0, "🐈\n");
    check({0, 9, 13, 17, 21});
    edit(1, 0, "s");
    check({10, 14, 18, 22});
    edit(21, 0, "_");
    check({10, 14, 23});
    edit(10, 4, "");
    check({10, 19});
    auto visible = highlights.view(11, 20);
    CHECK(!visible.empty() && visible.front().begin == 10);
    visible.skipTo(19);
    CHECK(!visible.empty() && visible.front().begin == 19);
    visible.skipTo(20);
    CHECK(!visible.empty() && visible.front().begin == 19);
    CHECK(highlights.view(13, 19).empty());
    CHECK(highlights.view(11, 11).empty());
    edit(5, 5, "");
    check({5, 14});
    edit(5, 3, "abc");
    check({14});
    lines.replace(text, 0, 0, " ");
    edit(1, 0, " ");
    check({});
    highlights.install(tokens, 19, lines.edit().sequence);
    highlights.clear();
    check({});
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
    const Array items{Object{{"label", "label"}, {"textEdit", edit}, {"detail", "int"}, {"kind", 6}},
                      Object{{"label", "snippet"}, {"insertTextFormat", 2}},
                      Object{{"label", "extra"}, {"additionalTextEdits", Array{edit}}},
                      Object{{"label", "bad"}, {"textEdit", Object{{"range", reversed}}}},
                      Object{{"insertText", "word"}, {"label", "fallback"}}};
    auto choices = completions(Object{{"items", items}});
    CHECK(choices.size() == 2 && choices[0].text == "item" && choices[0].detail == "int");
    CHECK(choices[0].kind == CodeKind::Variable && choices[1].kind == CodeKind::Unknown);
    auto fn = completions(Array{Object{{"label", "foo"}, {"kind", 3},
        {"labelDetails", Object{{"detail", "(float)"}, {"description", "int"}}}},
        Object{{"label", "other"}, {"kind", 266}}});
    CHECK(fn.size() == 2 && fn[0].kind == CodeKind::Function && fn[0].text == "foo");
    CHECK(fn[0].detail == "(float)  int" && fn[1].kind == CodeKind::Unknown);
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

void actions(const std::filesystem::path& file) {
    const auto name = uri(file);
    const Versions versions{{file, 5}};
    const Object first{{"start", position({})}, {"end", position({})}};
    const Object header{{"newText", "#include <memory>\n"}, {"range", first}};
    const Object replacement{{"newText", "unique_ptr"}, {"range", span}};
    auto complete = [&](Array extra) {
        return completions(Array{Object{{"label", "unique_ptr"}, {"textEdit", replacement},
                                        {"additionalTextEdits", std::move(extra)}}});
    };
    auto options = complete({header});
    CHECK(options.size() == 1 && options.front().imports.size() == 1 &&
          options.front().imports.front().text == "#include <memory>\n" && options.front().detail.contains("Auto import"));
    CHECK(complete({header, Object{{"range", reversed}, {"newText", "bad"}}}).empty());
    CHECK(formatting(Array{header, replacement}).size() == 2);
    CHECK(formatting(Array{header, Object{{"range", first}, {"newText", "x"}, {"annotationId", "1"}}}).empty());
    const Object edit{{"changes", Object{{name, Array{replacement}}}}};
    const Object fix{{"title", "Insert type"}, {"kind", "quickfix"}, {"edit", edit}};
    auto actions = fixes(Array{Object{{"title", "Command"}, {"command", "unsafe"}},
                               Object{{"title", "Disabled"}, {"disabled", Object{}}, {"edit", edit}},
                               Object{{"title", "Other"}, {"kind", "refactor"}, {"edit", edit}}, fix,
                               Object{{"title", "Preferred"}, {"isPreferred", true}, {"edit", edit}}}, versions);
    CHECK(actions.size() == 2 && actions.front().title == "Preferred" && actions.back().edits.size() == 1);
    const Object diagnostic{{"range", span}, {"code", 42}, {"source", "example"}, {"message", "test"},
                            {"data", Object{{"fix", 10}}}};
    auto context = fixContext({1, 3}, issues(Array{diagnostic}));
    CHECK(context.at("range") == Value(span) && list(field(context.at("context"), "diagnostics")) == Array{diagnostic});
    CHECK(list(field(fixContext({}, issues(Array{diagnostic})).at("context"), "diagnostics")).empty());
    Array labels{Object{{"value", ": "}}, Object{{"value", "int"}}};
    auto hints = typeHints(Array{Object{{"position", position({2, 3})}, {"label", ": float"}},
                                 Object{{"position", position({1, 4})}, {"label", labels}, {"kind", 1}},
                                 Object{{"position", position({})}, {"label", "argument:"}, {"kind", 2}},
                                 Object{{"position", position({})}, {"label", "foo\n"}, {"kind", 1}},
                                 Object{{"label", "missing position"}, {"kind", 1}}});
    CHECK(hints.size() == 2 && hints[0].at == LspPosition{1, 4} && hints[0].label == ": int" &&
          hints[1].label == ": float");
}
}

int main() {
    const auto file = std::filesystem::current_path() / u8"A #%\u00e9.cpp";
    positions();
    semantics();
    retainedSemantics();
    changes();
    navigation(file);
    hints();
    workspaceEdits(file);
    actions(file);
}
