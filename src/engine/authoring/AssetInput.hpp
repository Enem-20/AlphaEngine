#pragma once
#include <Alpha/Contracts/Result.hpp>
#include <filesystem>
#include <Alpha/Contracts/IO.hpp>
#include <string_view>

namespace Alpha::Engine::Authoring {
inline std::string_view imageExtension(std::string_view bytes) {
    if (bytes.starts_with("\x89PNG\r\n\x1a\n")) return ".png";
    if (bytes.starts_with("\xff\xd8\xff")) return ".jpg";
    if (bytes.starts_with("BM")) return ".bmp";
    return {};
}

// Decode local URIs before checking each path component. Never follow links or open URLs.
inline Result<std::filesystem::path> assetDependency(const std::filesystem::path& directory,
                                                     std::string_view name, bool uri) {
    if (directory.empty() || name.empty() || name.size()>1024) return fail("Invalid asset dependency");
    std::u8string local;
    auto hex=[](char c)->int {
        if (c>='0' && c<='9') return c-'0';
        if (c>='A' && c<='F') return c-'A'+10;
        if (c>='a' && c<='f') return c-'a'+10;
        return -1;
    };
    for (std::size_t i=0;i<name.size();++i) {
        unsigned char c=name[i];
        if (uri && c=='%') {
            if (i+2>=name.size() || hex(name[i+1])<0 || hex(name[i+2])<0) return fail("Invalid asset URI");
            c=static_cast<unsigned char>(16*hex(name[i+1])+hex(name[i+2]));
            i+=2;
        }
        if (c<32 || c==':' || c==';' || (uri && c=='\\')) return fail("Invalid asset path");
        local.push_back(c=='\\' ? '/' : c);
    }
    std::filesystem::path path=directory,relative(local);
    if (relative.has_root_path()) return fail("Absolute asset dependency");
    std::error_code ec;
    for (auto& p : relative) {
        if (p==".") continue;
        if (p==".." || p.empty()) return fail("Invalid parent directory in asset path");
        path/=p;
        if (std::filesystem::is_symlink(path,ec) || ec) return fail("Missing or linked asset dependency");
    }
    return path;
}
inline Result<std::string> assetBytes(const std::filesystem::path& path,std::size_t limit) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(std::filesystem::symlink_status(path,ec)))
        return fail("Expected a local regular asset file");
    const auto n = std::filesystem::file_size(path,ec);
    if (ec || !n || n > limit) return fail("Empty or oversized asset");
    Alpha::IO::InputFile input(path,Alpha::IO::binary);
    std::string bytes(n,'\0');
    if (!input.read(bytes.data(),std::size_t(n))) return fail("Cannot read asset");
    return bytes;
}
}
