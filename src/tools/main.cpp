#include <Alpha/Contracts/IO.hpp>
#include <string_view>

int canvas(std::string_view mode, const char* path);
int components(int, char**);
int hints(int, char**);
int shaders(int, char**);
int importReport(const char* folder);
int importAssets(const char* root, const char* output, const char* platform, const char* executable);

int main(int argc, char** argv) {
    if (argc > 1) {
        const std::string_view mode = argv[1];
        if ((mode == "canvas-read" || mode == "editor-lua") && argc == 3) return canvas(mode, argv[2]);
        if (mode == "components" && argc == 5) return components(argc - 1, argv + 1);
        if (mode == "hints" && argc >= 7) return hints(argc - 1, argv + 1);
        if (mode == "shaders" && argc == 5) return shaders(argc - 1, argv + 1);
        if (mode == "import-report" && argc == 3) return importReport(argv[2]);
        if (mode == "import" && argc == 5) return importAssets(argv[2],argv[3],argv[4],argv[0]);
    }
    Alpha::IO::err() << "AlphaTool import <project> <output> <platform>\n"
                 "AlphaTool import-report <output> > imports.html\n"
                 "AlphaTool components <source.lua> <header> <hints>\n"
                 "AlphaTool hints <template> <mode> <input> <binary> <output> [files...]\n"
                 "AlphaTool shaders <shade|slang> <prepare|pack> <source or stage>\n";
    return argc == 2 && std::string_view(argv[1]) == "--help" ? 0 : 1;
}
