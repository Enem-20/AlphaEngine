#include "Bake.hpp"
#include "Project.hpp"
#include <Alpha/Engine/Authoring/TileEdits.hpp>

#ifdef ALPHA_SCENE_ADAPTER
#include ALPHA_SCENE_ADAPTER
#else
namespace Scene2D {
void prepare(const Scene& scene, Bake& out) {
    for (const auto& o : scene.objects) {
        if (o.component("Group")) continue;
        if (text(o.data, "role") != "Empty2D")
            out.layers.push_back({o, get(o.data,"z"), 0,0,0,0, o.component("Sprite") != nullptr});
        if (o.component("Collider2D"))
            out.obstacles.push_back({{o.x, o.y}, o.field("Collider2D","width",o.width),
                                     o.field("Collider2D","height",o.height), false});
    }
}
void finish(const Scene&, Bake&) {}
}
#endif

namespace Scene2D {
void write(const fs::path& path, const std::string& bytes) {
    if (fs::is_regular_file(path) && fs::file_size(path) == bytes.size() && contents(path) == bytes) return;
    auto file = std::fopen(path.string().c_str(), "wb");
    require(file, "Cannot open " + path.string());
    auto n = std::fwrite(bytes.data(), 1, bytes.size(), file);
    require(std::fclose(file) == 0 && n == bytes.size(), "Failed to write " + path.string());
}

std::string depPath(const fs::path& path) {
    std::string out;
    for (char c : path.generic_string()) {
        if (c == ' ' || c == '#') out += '\\';
        if (c == '$') out += '$';
        out += c;
    }
    return out;
}

std::string emit(const Scene& scene, const Bake& bake, std::string name, std::string& video,
                 std::string& patterns, const fs::path& edits) {
    auto raster = convert(bake.canvas, bake.sprites, bake.palettes);
    require(raster.tiles.size() <= bake.tileLimit, "Tile patterns overlap reserved VRAM");
    auto mask = bake.collision(scene);
    std::string code = "#pragma once\n#include <Alpha/Engine/TileScene2D.hpp>\nnamespace " + name +
        " {\nnamespace MD = Alpha::Engine::MegaDrive;\n";
    auto num = [](auto value) { return std::to_string(value); };
    auto values = [&](const auto& items, unsigned count) {
        for (unsigned i = 0; i < count; ++i) {
            if (i % 20 == 0) code += '\n';
            code += num(items[i]) + ",";
        }
        code += "};\n";
    };
    unsigned colors = 16 * (bake.palettes + !bake.actors.empty());
    using Alpha::Authoring::TileEdits;
    auto source = TileEdits::from(raster, colors);
    patterns = source.encode();
    if (!edits.empty()) {
        TileEdits edited;
        require(edited.decode(contents(edits)), "Invalid pattern file " + edits.string());
        require(source.accepts(edited), "The converted tiles changed. Rebase or move " + edits.string());
        std::copy(edited.colors.begin(), edited.colors.end(), raster.colors.begin());
        raster.tiles = std::move(edited.tiles);
    }
    // Export the converted counts, adapter reservation and exact CRAM words
    // for the editor. None of this report is included in the ROM.
    video = "MDVIDEO1 " + num(raster.tiles.size()) + " " + num(bake.tileLimit) + " " + num(colors);
    for (unsigned i = 0; i < colors; ++i) video += " " + num(raster.colors[i]);
    video += '\n';
    code += "inline constexpr MD::Word colors[]{";
    values(raster.colors, colors);
    code += "inline constexpr MD::Tile tiles[]{\n";
    for (auto& tile : raster.tiles) {
        code += "{{";
        for (auto row : tile) code += num(row) + "u,";
        code += "}},\n";
    }
    code += "};\ninline constexpr MD::Word cells[]{";
    values(raster.cells, raster.cells.size());
    if (!mask.empty()) {
        code += "inline constexpr MD::Byte collision[]{";
        values(mask, unsigned(mask.size()));
    }
    if (!bake.actors.empty()) {
        code += "inline constexpr MD::TileActor actors[]{\n";
        for (const auto& a : bake.actors) {
            require(a.x >= 0 && a.y >= 0 && a.x < 320 && a.y < 224, "Actor spawn outside viewport");
            unsigned attr = (bake.palettes << 13) | (raster.spriteBase + a.first * 8);
            code += "{" + num(a.id) + "u," + num(a.x) + "," + num(a.y) + "," + num(a.anchorX) + "," +
                    num(a.anchorY) + "," + num(attr) + "," + num(a.frames) + "},\n";
        }
        code += "};\n"
                "inline constexpr const MD::TileActor* actor(unsigned id) { return MD::TileActors<actors>::find(id); }\n"
                "template<unsigned Id> consteval const MD::TileActor* actor() { return MD::TileActors<actors>::find<Id>(); }\n";
    } else {
        code += "inline constexpr const MD::TileActor* actor(unsigned) { return nullptr; }\n"
                "template<unsigned> consteval const MD::TileActor* actor() { return nullptr; }\n";
    }
    code += "inline constexpr MD::TileScene2D scene{colors,tiles,cells,";
    code += mask.empty() ? "nullptr," : "collision,";
    code += bake.actors.empty() ? "nullptr," : "actors,";
    code += num(colors) + "," + num(raster.tiles.size()) + "," + num(bake.actors.size()) + "," +
            num(scene.offsetX) + "," + num(scene.offsetY) + "};\n}\n";
    std::printf("%s: %zu layers, %zu obstacles, %zu actors, %zu patterns, %zu collision bytes\n",
        name.c_str(), bake.layers.size(), bake.obstacles.size(), bake.actors.size(), raster.tiles.size(), mask.size());
    return code;
}
}

int main(int argc, char** argv) try {
    using namespace Scene2D;
    const char* project = nullptr;
    if (argc >= 7 && std::string_view(argv[argc - 2]) == "--project") {
        project = argv[argc - 1];
        argc -= 2;
    }
    require(argc >= 5 && argc <= 8,
            "Usage: AlphaScene2D assets scene.json namespace output.hpp [output.mdvideo [source.mdtiles [patch.mdedit]]] [--project game.megadrive.json]");
    std::string name = argv[3];
    require(!name.empty() && name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_")
            == std::string::npos && !(name[0] >= '0' && name[0] <= '9'), "Invalid scene namespace");
    Assets assets(argv[1]);
    Scene scene(argv[2]);
    Bake bake;
    prepare(scene, bake);
    bake.compose(scene, assets);
    finish(scene, bake);
    std::string video, patterns;
    auto code = emit(scene, bake, name, video, patterns, argc == 8 ? argv[7] : "");
    if (project) code += projectCode(scene, bake, name, parse(project));
    std::string deps = depPath(argv[4]) + ": " + depPath(argv[2]);
    for (const auto& path : assets.inputs) deps += " " + depPath(path);
    write(std::string(argv[4]) + ".d", deps + "\n");
    if (argc >= 6) write(argv[5], video);
    if (argc >= 7) write(argv[6], patterns);
    write(argv[4], code);
} catch (const std::exception& error) {
    std::fprintf(stderr, "Scene2D: %s\n", error.what());
    return 1;
}
