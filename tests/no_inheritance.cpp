#include "../src/tools/editor/code/CppScanner.hpp"

#include <fstream>
#include <iostream>
#include <iterator>

namespace {
namespace fs = std::filesystem;

// Detect a base-clause, including implicit private/public bases and specializations.
// This is a lexical guard for owned source files. It does not expand macros.
std::size_t baseClause(std::string_view source) {
    Editor::cpp::Scanner scan{source};
    bool record = false;
    unsigned depth = 0;
    std::string_view previous;
    for (auto part = scan.next(); !part.text.empty(); part = scan.next()) {
        const auto text = part.text;
        if (part.directive) continue;
        if (record && (text == "(" || text == "[" || text == "<")) ++depth;
        else if (record && depth && (text == ")" || text == "]" || text == ">")) --depth;
        else if (depth) continue;
        else if (text == "struct" || text == "class") record = previous != "enum";
        else if (text == ":" && record) return part.begin;
        else if (text == "{" || text == "}" || text == ";" || text == "=" || text == ">" ||
                 text == "," || text == ")" || text == "*" || text == "&") record = false;
        previous = text;
    }
    return source.npos;
}

bool owned(const fs::path& path) {
    const auto file = path.generic_string();
    if (file.contains("/libvterm/") || file == "cmake/scripts/PlayStationStreams.hpp.in" ||
        file == "src/engine/platform/ps1/stdlib/iostream") return false;
    if (!path.has_extension()) return file.starts_with("src/engine/platform/");
    for (auto suffix : {".cpp", ".cxx", ".cc", ".h", ".hpp", ".hxx", ".ipp", ".tpp", ".inl", ".ixx",
                        ".inc", ".hpp.in", ".cpp.in", ".h.in"})
        if (file.ends_with(suffix)) return true;
    return false;
}
}

int main(int argc, char** argv) {
    if (argc != 2 || baseClause("template<class T> struct A<T> final : ns::B {};") == std::string_view::npos ||
        baseClause("class alignas(32) C /*...*/ : public B, D {};") == std::string_view::npos ||
        baseClause(R"(enum class E : int {}; /*class A:B*/ auto s="struct A:B"; struct C { int bit:1; };)") !=
            std::string_view::npos) return 2;
    const fs::path root = argv[1];
    bool ok = true;
    for (auto dir : {"src", "cmake", "external/preloaded/cmakelibs/AlphaMetaLogger",
            "external/preloaded/cmakelibs/AlphaRenderer", "external/preloaded/cmakelibs/ResourceManagement/src",
            "external/preloaded/cmakelibs/ThreadManagement/internal"}) {
        for (const auto& entry : fs::recursive_directory_iterator(root / dir)) {
            if (!entry.is_regular_file() || !owned(entry.path().lexically_relative(root))) continue;
            std::ifstream file(entry.path(), std::ios::binary);
            if (!file) return 2;
            std::string source(std::istreambuf_iterator<char>{file}, {});
            if (const auto at = baseClause(source); at != source.npos) {
                const auto line = 1 + std::count(source.begin(), source.begin() + at, '\n');
                std::cerr << entry.path() << ':' << line << ": prefer composition to inheritance\n";
                ok = false;
            }
        }
    }
    return !ok;
}
