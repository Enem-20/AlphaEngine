#pragma once

#include "CodeCall.hpp"

namespace Editor {
inline Status checkCodeCall() {
    CodeDocument doc;
    auto open = [&](std::string source) {
        doc.install("sample.cpp", std::move(source));
        doc.move(doc.text.size());
        doc.suggest();
        return CodeCall::needsServer(doc);
    };
    if (open("halfHeightAt(") || open("if (") || open("// world.view.halfHeightAt(") ||
        open("/* text\nworld.view.halfHeightAt(") || open("auto text = \"world.view.halfHeightAt(") ||
        open("template<Application T> void run(T& app) { app.start("))
        return fail("Local or inactive text requested clangd");
    if (!open("view->halfHeightAt (") || !open("Camera::halfHeightAt(") || !open("world.view.halfHeightAt("))
        return fail("Qualified C++ call omitted signature lookup");
    CodeCall call;
    if (!call.ask(doc) || !call.immediate() || !call.dispatch()) return fail("Missing first signature request");
    const auto start = doc.cursor;
    doc.replace("width");
    doc.suggest();
    call.update(doc, true);
    if (call.immediate() || !call.dispatch() || call.dispatch()) return fail("Signature request lost after typing");
    doc.move(start + 2);
    if (call.update(doc, false)) return fail("Cursor motion cancelled a pending signature");
    constexpr auto label = "halfHeightAt(float width)";
    call.receive(label);
    doc.move(doc.text.size());
    doc.replace(" + (\")\" /* ) */");
    call.update(doc, true);
    if (call.help() != label || call.dispatch()) return fail("Editing arguments lost or reissued a signature");
    doc.replace("),\ngetScale(");
    if (!call.ask(doc) || !call.dispatch()) return fail("Nested signature request missing");
    call.receive("getScale()");
    if (call.help() != "getScale()") return fail("Missing inner signature");
    doc.replace(")");
    call.update(doc, true);
    if (call.help() != label) return fail("Outer signature was not restored");
    doc.replace(",");
    if (!call.ask(doc) || !call.dispatch()) return fail("Missing parameter signature refresh");
    call.receive({});
    if (call.help() != label) return fail("Empty refresh discarded a valid signature");
    doc.replace(")");
    call.update(doc, true);
    if (!call.help().empty() || call.dispatch()) return fail("Signature survived a closing parenthesis");
    doc.move(start);
    if (!call.ask(doc) || !call.dispatch()) return fail("Explicit signature request missing");
    doc.move(start - 1);
    if (!call.update(doc, false)) return fail("Cursor left the call without cancellation");
    call.receive(label);
    if (!call.help().empty()) return fail("Late signature appeared outside the call");
    open("draw(42, // )\n    bar, ");
    if (!call.ask(doc) || !call.dispatch()) return fail("Missing multiline signature request");
    call.receive(label);
    doc.replace("0)");
    call.update(doc, true);
    if (!call.help().empty()) return fail("Multiline signature survived closing parenthesis");
    return {};
}
}
