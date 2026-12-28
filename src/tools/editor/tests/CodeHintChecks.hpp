#pragma once

#include "CodeDocument.hpp"

namespace Editor {
inline Status checkCodeHints() {
    CodeDocument doc;
    auto type = [&](std::string source, const char* path = "sample.cpp") {
        doc.install(path, std::move(source));
        doc.move(doc.text.size());
        doc.suggest();
    };
    auto single = [&](std::string_view name, std::string_view hint) {
        return doc.choices.size() == 1 && doc.choices.front() == name && doc.hint() == hint;
    };
    auto suggests = [&](std::string_view candidate, CodeKind expected) {
        auto item = std::ranges::find(doc.choices, candidate);
        return item != doc.choices.end() && doc.choiceKind(item - doc.choices.begin()) == expected;
    };
    type("int distanceLeft = 0; distan");
    if (!suggests("distanceLeft", CodeKind::Variable)) return fail("Missing variable kind");
    type("struct Lantern {}; Lant");
    if (!suggests("Lantern", CodeKind::Struct)) return fail("Missing struct kind");
    type("local distanceLeft = 0\ndistan", "sample.lua");
    if (!suggests("distanceLeft", CodeKind::Variable)) return fail("Missing Lua variable kind");
    type("pri", "sample.lua");
    if (!suggests("print", CodeKind::Function)) return fail("Missing Lua builtin kind");
    type("function bag:describe(item) end\nbag:des", "sample.lua");
    if (!suggests("describe", CodeKind::Method)) return fail("Missing Lua method kind");
    type("norma", "light.slang");
    if (!suggests("normalize", CodeKind::Function)) return fail("Missing Slang function kind");
    type("floa", "light.slang");
    if (!suggests("float3", CodeKind::Type)) return fail("Missing Slang type kind");
    type(R"({"type":"Label","te)", "hud.ui.json");
    if (!suggests("text", CodeKind::Property)) return fail("Missing JSON property kind");
    type("ret");
    doc.suggestions({{"retry", "bool", {}, {}, CodeKind::Variable}});
    if (!suggests("retry", CodeKind::Variable) || !suggests("return", CodeKind::Keyword) ||
        !doc.hasSuggestionDetail() || doc.hint() != "bool")
        return fail("Mixed LSP and builtin kinds lost");
    doc.accept();
    if (doc.text != "retry") return fail("Inserted completion metadata");
    type("template<Application T> Status run(Runtime& runtime) { T app; app.st");
    if (!suggests("start", CodeKind::Method)) return fail("Missing application method kind");
    if (!single("start", "app.start(Runtime& runtime) -> Status") || codeHelp(doc.hint()).empty())
        return fail("Missing application startup completion");
    doc.accept();
    if (!doc.text.ends_with("app.start") || doc.signature(doc.cursor - 5, doc.cursor) != doc.hint())
        return fail("Application member hover lost its receiver");
    doc.replace(" (getRuntime(), ");
    if (doc.hint() != "app.start(Runtime& runtime) -> Status") return fail("Nested call lost the outer signature");
    type("template<Game::Application A> void run(A& session) { session.fr");
    if (!single("frame", "session.frame(Runtime& runtime, float dt) -> Status"))
        return fail("Cannot resolve application parameter");
    type("Game::RegisteredApplication<Scenes, Input, Empty, Registry> app;\nMUST(app.st");
    if (!single("start", "app.start(Runtime& runtime) -> Status")) return fail("Missing registered application start");
    type("Game::SceneApplication<Scenes, Input, Empty> app;\nMUST(app.fr");
    if (!single("frame", "app.frame(Runtime& runtime, float dt) -> Status")) return fail("Missing scene application frame");
    type("template<class T>\nconcept Application = requires(T& app, Runtime& runtime, float dt) {\n    { app.st");
    if (!single("start", "app.start(Runtime& runtime) -> Status")) return fail("Missing application requirement");
    type("Container<Game::SceneApplication<Scenes, Input, Empty>> app; app.start(");
    if (!doc.hint().empty()) return fail("Nested application attributed its methods to a container");
    type("struct Launcher { bool start(int level); private: void stop(); }; Launcher* current; current->st");
    if (!single("start", "current->start(int level) -> bool")) return fail("Cannot resolve user method");
    type("template<Application T> void launch() { SessionStorage<T> session; auto& game = session.get(); game.st");
    if (!single("start", "game.start(Runtime& runtime) -> Status")) return fail("Missing session method");
    type("struct Other { int state(); }; Other app; app.start(");
    if (!doc.hint().empty()) return fail("A variable name alone implied the application contract");
    type("function app:start(level) end\napp.st", "sample.lua");
    if (!single("start", "app.start(self, level)")) return fail("Lua dot call lost its explicit self argument");
    doc.suggestions({{"start()", "LuaLS", {}}});
    if (!single("start()", "LuaLS")) return fail("Lua language server suggestion duplicated a local method");
    type("app.start = function(self, level) end\napp:st", "sample.lua");
    if (!single("start", "app:start(level)")) return fail("Lua method completion repeated self");
    type("function app.start(level) end\napp:st", "sample.lua");
    if (!doc.choices.empty()) return fail("Lua function incorrectly offered as a method");
    type("function app.start(level) end\napp.start(", "sample.lua");
    if (doc.hint() != "app.start(level)") return fail("Lua function signature missing at call site");
    doc.install("draft.lua", "");
    doc.replace("function app.start(id) end\napp.st");
    doc.suggest();
    if (!single("start", "app.start(id)")) return fail("Missing Lua completion in unsaved text");
    doc.move(doc.text.find("id"));
    doc.move(doc.cursor + 2, true);
    doc.replace("scene");
    doc.move(doc.text.size());
    doc.suggest();
    if (!single("start", "app.start(scene)")) return fail("Stale Lua parameter after typing");
    doc.undo();
    doc.move(doc.text.size());
    doc.suggest();
    if (!single("start", "app.start(id)")) return fail("Lua signature lost on undo");
    type("ui.mo", "sample.lua");
    if (!single("mount", "ui.mount(self, root)") || codeHelp(doc.hint()).empty())
        return fail("Missing Lua UI dot-call help");
    type("local title = \"ui:mo", "sample.lua");
    if (!doc.choices.empty() || !doc.hint().empty()) return fail("Lua method suggested in a string");
    type("--[=[\nfunction svc:start(a) end\n]=]\nsvc:st", "sample.lua");
    if (!doc.choices.empty()) return fail("Commented Lua method was indexed");
    doc.move(0);
    doc.move(5, true);
    doc.replace("");
    doc.move(doc.text.size());
    doc.suggest();
    if (!single("start", "svc:start(a)")) return fail("Uncommented Lua method not indexed");
    doc.undo();
    doc.move(doc.text.size());
    doc.suggest();
    if (!doc.choices.empty()) return fail("Undo did not restore Lua lexical state");
    type("function svc:start(a) end\nfunction svc:start(b,c) end\nsvc:st", "sample.lua");
    doc.move(doc.text.find("(a)") + 1);
    doc.replace("z");
    doc.undo();
    doc.move(doc.text.size());
    doc.suggest();
    if (!single("start", "svc:start(b,c)")) return fail("Undo changed Lua declaration precedence");
    type("function ui.app:launch(id) end\nui.app:lau", "sample.lua");
    if (!single("launch", "ui.app:launch(id)")) return fail("Lost nested Lua receiver");
    type("void f(Runtime& x) { int n = 1'000; // x.dr");
    if (!doc.choices.empty() || !doc.hint().empty()) return fail("Digit separator consumed a comment");
    type("void f(Runtime& x) { int n = 0xAB'CD; x.dr");
    if (doc.choices.empty()) return fail("Hex separator consumed a receiver");
    type("template<Application T> void game(T& x) {}\ntemplate<class T> void print(T& x) { x.st");
    if (!doc.choices.empty()) return fail("Application type leaked across template scopes");
    type("/* template<Application T> */ void test(T x) { x.st");
    if (!doc.choices.empty()) return fail("Template in a comment changed method resolution");
    type("void f(Runtime& x) { R\"bad\n(x.dr");
    if (doc.choices.empty()) return fail("Malformed raw string delimiter crossed a line");
    return {};
}
}
