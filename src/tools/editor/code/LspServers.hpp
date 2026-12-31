#pragma once

#include "LspTransport.hpp"
#include <filesystem>
#include <Alpha/Json/Json.hpp>
#include <string>
#include <vector>

namespace Editor {
enum class LspLanguage { None, Cpp, Lua, Slang };

struct LspServer {
    std::filesystem::path executable;
    std::vector<std::string> arguments;
    std::string name;
    LspLaunch launch{LspLaunch::Default};
    LspTransport::Prepare prepare{};
};

LspLanguage lspLanguage(const std::filesystem::path& file);
bool builtinCpp();
LspServer lspServer(LspLanguage language, const std::filesystem::path& build);
Alpha::Json::Object lspSettings(LspLanguage language, const std::filesystem::path& root,
                                const std::filesystem::path& build);
}
