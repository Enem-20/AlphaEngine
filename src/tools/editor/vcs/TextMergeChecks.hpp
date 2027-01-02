#pragma once
#include "TextMerge.hpp"
#include "DiffView.hpp"
#include <Alpha/Engine/SaveFile.hpp>
#include <chrono>

namespace Editor::Vcs {
inline Status checkTextMerge() {
    using Choice=TextMerge::Choice;
    TextMerge merge;
    auto clean=[&](std::string_view base,std::string_view a,std::string_view b,std::string_view expected) {
        for (int i=0;i<2;++i) {
            if (!merge.load(a,b,base) || !merge.ready() || merge.resolve()!=expected) return false;
            std::swap(a,b);
        }
        return true;
    };
    if (!clean("", "", "first", "first") || !clean("a\r\nb\n", "a\nb\n","a\r\nb","a\nb") ||
        !clean("a\nb\nc\n","a\nB\nc\n","a\nb\nC\n","a\nB\nC\n") ||
        !clean("one\nmid\nend","mid\nend","one\nmid\nend\nmore\n","mid\nend\nmore\n") ||
        !clean("a\nb\n","a\nnew\nb\n","a\nB\n","a\nnew\nB\n") ||
        !clean("1\n2\n3\n","A\n2\n3\n","A\n2\nC\n","A\n2\nC\n") ||
        !clean("хлеб\nсыр\n","хлеб\nмасло\n","мёд\nсыр\n","мёд\nмасло\n") ||
        !clean("a\nx\nx\nb\n","a\nx\nx\nB\n","A\nx\nx\nb\n","A\nx\nx\nB\n"))
        return fail("Text merge changed an untouched line or its terminator");
    for (auto bad : {std::string_view("A\0B",3),std::string_view("\xff"),std::string_view("\x01")})
        if (merge.load(bad,"","") || merge.load("",bad,"") || merge.load("","",bad))
            return fail("Binary or invalid UTF-8 accepted as merge input");
    if (merge.load(std::string(150000,'\n'),"","") || merge.load("","",std::string((4u<<20)+1,' ')))
        return fail("Oversize merge was not rejected");
    if (!merge.load("X\nb\nZ\n","Y\nb\nW\n","a\nb\nc\n") ||
        merge.remaining()!=2 || merge.ready() || merge.resolve() || merge.conflicts()[1].line!=3)
        return fail("Two independent text conflicts must be resolved separately");
    merge.choose(0,Choice::Incoming);
    merge.choose(1,Choice::Local);
    if (merge.resolve()!="Y\nb\nZ\n") return fail("Wrong side of text merge selected");
    merge.choose(1,Choice::Pending);
    if (merge.ready()) return fail("Clearing the decision did not block saving");
    merge.choose(1,Choice::Ancestor);
    if (merge.resolve()!="Y\nb\nc\n") return fail("Could not keep the ancestor text");
    if (!merge.load("a","a\nb\n","a\n") || merge.ready()) return fail("A missing newline pasted two lines together");
    if (!merge.load("a\nx\nb\n","a\ny\nb\n","a\nb\n") || merge.remaining()!=1)
        return fail("Two insertions at the same byte offset should conflict");
    if (!merge.load("a\nf\n","a\nb\nC\nd\nE\nf\n","a\nb\nc\nd\ne\nf\n") || merge.remaining()!=1)
        return fail("A deletion spanning several edits was split");
    merge.choose(0,Choice::Incoming);
    if (merge.resolve()!="a\nb\nC\nd\nE\nf\n") return fail("Unchanged lines within the conflict were lost");
    return {};
}

inline Status checkTextMergeUi(Runtime& runtime, Surface& ui) {
    namespace fs=std::filesystem;
    DiffView view;
    std::error_code ec;
    auto out=fs::temp_directory_path(ec);
    if (ec) return fail("No temporary directory for merge test");
    out/="alpha-merge-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count())+".txt";
    view.load("image.bin",std::string("a\0b",3),"other");
    if (view.merge("",out)) return fail("Binary revision allowed text merge");
    view.load("scene.json",R"({"objects":[]})",R"({"objects":[{"id":1}]})");
    if (view.merge("{}",out)) return fail("Scene merge accepted a non-scene ancestor");
    view.load("scene.json",R"({"objects":[]})",R"({})");
    if (view.merge(R"({"objects":[]})",out)) return fail("Scene validation bypassed through text merge");
    view.load("temporary",R"({"objects":[]})",R"({})");
    if (view.merge(R"({"objects":[]})",out)) return fail("Temporary files bypassed scene validation");
    view.load("script.lua","print(1)\r\n","print(2)\n");
    if (!view.merge("print(3)\r\n",out)) return fail("Could not merge a Lua script");
    auto click=[&](int x,int y) {
        ui.begin(nullptr);
        ui.mouse.inside=ui.mouse.pressed=true;
        ui.mouse.x=x;
        ui.mouse.y=y;
        view.draw(ui,runtime.draw(),{0,0,950,400});
        return ui.finish();
    };
    if (!click(30,12) || fs::exists(out,ec)) return fail("Unresolved text saved");
    if (!click(125,66) || !click(282,12) || !click(42,12) || !view.saved())
        return fail("Choice, preview or save failed");
    auto contents=readDocumentFile(out);
    view.load("script.lua","one","two");
    const bool blocked=view.merge("one",out) && bool(click(42,12)) && !view.saved();
    auto after=readDocumentFile(out);
    fs::remove(out,ec);
    if (!blocked || contents!="print(2)\n" || contents!=after || ec)
        return fail("Merge changed the line terminator or overwrote the target");
    return {};
}
} // namespace Editor::Vcs
