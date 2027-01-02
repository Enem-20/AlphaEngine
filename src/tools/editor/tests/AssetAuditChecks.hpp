#pragma once

#include "AssetAudit.hpp"
#include "RetroPatterns.hpp"
#include "RetroAtlas.hpp"
#include <Alpha/Engine/SaveFile.hpp>
#include <algorithm>
#include <map>

namespace Editor {
inline Alpha::Engine::Status checkAssetAudit(const std::filesystem::path& root) {
    using namespace Alpha::Engine;
    namespace fs = std::filesystem;
    using Key = AssetAudit::Key;
    const auto assets = root / "assets";
    const auto material = assets / "materials/Card.mat";
    const auto scene = assets / "scenes/Room.json";
    const auto video = root / "build/md/Room.mdvideo";
    const auto profile = root / "build/md/Walk.retroprofile";
    constexpr auto capture = R"({"schema":"AlphaRetro1","frames":30,"budgetNs":16000000,"p50Ns":51,"p95Ns":61,"p99Ns":70,"peakNs":72,"late":0,"held":0,"ram":65536,"width":320,"height":224,"moving":true})";
    constexpr auto base = R"({"name":"Room","objects":[{
         "id":1,"name":"Card","role":"Rectangle","x":1,"y":1,"width":8,"height":8,"z":0,"depth":1,
         "rx":0,"ry":0,"rz":0,"scaleX":1,"scaleY":1,"scaleZ":1,"model":"","color":"#ffffff",
         "material":"materials/Card.mat"}]})";
    constexpr auto mat = R"({"texture":"textures/card.png","also":"textures/card.png"})";
    for (const auto& [path, text] : std::map<fs::path, std::string>{
            {scene, base}, {assets / "scenes.json", R"({"scenes":["scenes/Room.json"]})"},
            {material, mat}, {assets / "textures/card.png", "tile"}, {assets / "old.png", "tile"},
            {assets / "next.png", "diff"}, {assets / "a.json", R"(["b.json"])"}, {assets / "b.json", R"(["a.json"])"},
            {root / "src/Game.cpp", R"(auto image = "12345678-1234-4234-8234-123456789abc";)"},
            {root / "asset-guids.json", R"({"12345678-1234-4234-8234-123456789abc":"assets/next.png"})"},
            {root / "limits.json", R"({"objects":9,"ps1":{"objects":1}})"},
            {video, "MDVIDEO1 3 10 16 0 2 4 6 8 10 12 14 0 0 0 0 0 0 0 0\n"},
            {profile, capture}, {root / "build/ps/Room.memory", "RAM1 8192 4096 1024\n"}})
        if (auto status = writeDocumentFile(path, text); !status) return status;
    auto audit = AssetAudit::inspect(root);
    if (!audit) return fail(audit.error());
    if (audit->emulator.size()!=1 || audit->emulator[0].p99!=70 || !audit->emulator[0].moving ||
        !std::ranges::any_of(audit->budgets,[](auto& b){return b.name.starts_with("PS1 preflight");}))
        return fail("Missing emulator results or preflight");
    Alpha::Authoring::TileEdits image;
    image.tiles.resize(2);
    image.colors.resize(16);
    image.source=1234;
    auto input=root/"build/md/Room.mdtiles";
    if (auto s=writeDocumentFile(input,image.encode());!s) return s;
    RetroPatterns art;
    if (!art.load(root,input)) return fail("Cannot open pattern file");
    art.color(1,0xeee);
    art.paint(1,0,0,1);
    art.paint(1,7,0,2);
    art.undo();
    if (!art.save() || !art.load(root,input) || art.dirty() ||
        art.data.colors[1]!=0xeee || art.data.tiles[1][0]!=0x10000000u ||
        art.data.paint(0,0,0,2) || art.data.paint(1,8,0,7) || art.data.decode("MDT1"))
        return fail("Palette or tile edits did not round-trip");
    art.color(1,0);
    if (!writeDocumentFile(root/"retro/Room.mdedit","changed") || art.save())
        return fail("Overwrote an external edit");
    RetroAtlas layout;
    for (unsigned i=0;i<4;++i)
        layout.items.push_back({std::to_string(i),128,128,std::vector<std::uint16_t>(128*128,std::uint16_t(1+i))});
    layout.pack();
    if (layout.failures || layout.atlas->size()!=1 || layout.atlas->page(0).pixels[65535]!=4 ||
        layout.bytes()!=131072 || !layout.save(root/"build/Atlas.hpp") || layout.save(root/"build/Atlas.hpp"))
        return fail("Atlas packing, export or overwrite protection failed");
    auto find = [&](std::string_view path) -> Key {
        auto it = std::ranges::find(audit->files, path, &AssetAudit::File::path);
        return it == audit->files.end() ? AssetAudit::none : Key(it - audit->files.begin());
    };
    const auto room = find("assets/scenes/Room.json"), texture = find("assets/textures/card.png");
    const auto old = find("assets/old.png"), next = find("assets/next.png");
    if (room == AssetAudit::none || texture == AssetAudit::none || next == AssetAudit::none ||
        old == AssetAudit::none || audit->scenes != 1 || audit->sizes.size() != 8 || audit->links != 6 ||
        audit->files[texture].users.size() != 1 || audit->files[next].users.size() != 1 ||
        audit->footprint(room) != std::string_view(base).size() + std::string_view(mat).size() + 4 ||
        audit->footprint(find("assets/a.json")) != 20 || audit->unlinked != std::vector<Key>{old} ||
        audit->duplicates.size() != 1 || audit->redundant != 4 || audit->files[texture].sameAs != old)
        return fail("Asset sizes, duplicate checks or directed references disagree");
    if (audit->issues.size() != 1 || !audit->issues.front().detail.contains("reload objects") ||
        !std::ranges::any_of(audit->budgets, [](auto& b) { return b.used == 5120 && b.limit == 8192; }) ||
        !std::ranges::any_of(audit->budgets, [](auto& b) { return b.used == 96 && b.limit == 320; }) ||
        !std::ranges::any_of(audit->budgets, [](auto& b) { return b.palette.size() == 16 && b.palette[7] == 14; }))
        return fail("Scene, RAM or video limits do not match build data");
    const auto exportPath = root / "build/results.json";
    if (auto status = audit->save(exportPath); !status) return status;
    auto report = readDocumentFile(exportPath);
    if (!report || !decodeDocument(*report, "json") || !report->contains("cramWords"))
        return fail("Invalid asset report");
    if (auto s = writeDocumentFile(material, R"({"texture":"textures/missing.png"})"); !s) return s;
    if (auto s = writeDocumentFile(scene, "{broken"); !s) return s;
    if (auto s = writeDocumentFile(video, "MDVIDEO1 3 10 80"); !s) return s;
    auto broken = AssetAudit::inspect(root);
    if (!broken || broken->scenes || broken->issues.size() < 3 ||
        !std::ranges::any_of(broken->issues, [](auto& item) { return item.detail.contains("textures/missing.png"); }))
        return fail("Invalid scenes or missing links were accepted");
    std::stop_source stop;
    stop.request_stop();
    if (AssetAudit::inspect(root, stop.get_token())) return fail("Cancelled audit published partial results");
    return {};
}
}
