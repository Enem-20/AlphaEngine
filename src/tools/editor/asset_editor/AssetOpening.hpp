#pragma once
#include <Alpha/Contracts/IO.hpp>
#include "AssetDrop.hpp"
#include "Project.hpp"
#include "ProjectIndex.hpp"
namespace Editor {
struct AssetOpening {
    using Path = std::filesystem::path;
    enum class Kind { Invalid, Text, Preview, Origin, Info, TooLarge };
    Kind kind{};
    bool drag{};
    std::string message;
    static bool editable(const Path& file) {
        auto ext = file.extension().string();
        static constexpr std::string_view text[]{
            ".lua",  ".slang", ".slangh", ".cpp",   ".hpp",  ".h",     ".c",         ".cc",  ".cxx",
            ".hxx",  ".inl",   ".inc",    ".json",  ".mat",  ".cmake", ".in",        ".txt", ".md",
            ".glsl", ".frag",  ".vert",   ".shade", ".yaml", ".yml",   ".toml",      ".ini", ".cfg",
            ".xml",  ".csv",   ".sh",     ".cmd",   ".ps1",  ".py",    ".gitignore", ".fnt"};
        return std::ranges::find(text, ext) != std::end(text) || file.filename() == ".gitignore";
    }

    static AssetOpening resolve(const Path& root, const Path& path, bool fromSearch, bool match,
                                bool preview, bool (*supports)(const Path&, const Path&) = nullptr) {
        namespace fs = std::filesystem;
        std::error_code ec;
        auto relative = path.lexically_relative(root);
        if (relative.empty() || *relative.begin() == ".." || fs::canonical(path, ec) != path || ec ||
            !fs::is_regular_file(path, ec))
            return {};
        auto size = fs::file_size(path, ec);
        if (ec) return {};
        bool large = size > ProjectSearch::maxBytes;
        if (match) return {large ? Kind::TooLarge : Kind::Text};
        auto ext = AssetImport::extension(path);
        bool model = AssetImport::model(path);
        bool draggable = model || ext == ".mat" || ext == ".mtl";
        bool drag = draggable && !fromSearch;
        if (preview && *relative.begin() == "assets" && (draggable || ModelImport::image(path) ||
            (supports && supports(path, root / "assets"))))
            return {Kind::Preview, drag};
        if (originName(path.lexically_relative(root / "assets/origins").generic_string()))
            return {Kind::Origin, !fromSearch};
        if (model) return {Kind::Info, drag, "Drag model onto a scene"};
        if (!large && editable(path)) return {Kind::Text, drag};
        if (!large) {
            Alpha::IO::InputFile stream(path, Alpha::IO::binary);
            char header[8192];
            stream.read(header, sizeof header);
            if ((stream || stream.eof()) && !std::string_view(header, stream.gcount()).contains('\0'))
                return {Kind::Text};
        }
        return {Kind::Info, drag, relative.generic_string() + "   " + std::to_string(size) + " bytes"};
    }
};
}
