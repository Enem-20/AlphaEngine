#pragma once
#include "AssetAudit.hpp"
#include <Alpha/Engine/Authoring/ImageDecode.hpp>
#include <Alpha/Engine/FixedAtlas.hpp>
#include <Alpha/Engine/SaveFile.hpp>
#include <algorithm>
#include <memory>
#include <array>

namespace Editor {
// A proposed pack for the PS1 renderer. Reuse the runtime skyline allocator.
// Storage is allocated only when an author requests a preview.
struct RetroAtlas {
    struct Item {
        std::string name;
        unsigned w{}, h{};
        std::vector<std::uint16_t> pixels;
        Alpha::Engine::AtlasRegion region{};
        std::string error;
    };
    std::vector<Item> items;
    std::array<unsigned,3> rows{};
    unsigned occupied{}, failures{};
    std::unique_ptr<Alpha::Engine::FixedAtlas<3>> atlas;

    static Item image(const std::filesystem::path& root, const AssetAudit::File& file) {
        using namespace Alpha::Engine;
        const auto path = root / std::filesystem::path(std::u8string(file.path.begin(), file.path.end()));
        Item item;
        item.name = file.path;
        std::error_code ec;
        if (!std::filesystem::is_regular_file(std::filesystem::symlink_status(path, ec)) ||
            std::filesystem::file_size(path, ec) > (64u << 20)) {
            item.error = "Missing or larger than 64 MiB";
            return item;
        }
        auto bytes = readDocumentFile(path);
        if (!bytes) { item.error = bytes.error(); return item; }
        auto image = Authoring::decodeImage(*bytes);
        if (!image) { item.error = image.error(); return item; }
        const auto maximum = std::max({256u, image->width, image->height});
        auto scale = [=](unsigned v) { return std::max(1u, (256*v + maximum/2) / maximum); };
        item.w = scale(image->width);
        item.h = scale(image->height);
        item.pixels.resize(item.w * item.h);
        for (unsigned y=0; y<item.h; ++y)
            for (unsigned x=0; x<item.w; ++x)
                item.pixels[y*item.w+x] = TexturePage::pack(image->sample(
                    unsigned((std::uint64_t(2*x+1)*image->width)/(2*item.w)),
                    unsigned((std::uint64_t(2*y+1)*image->height)/(2*item.h))));
        return item;
    }

    void pack() {
        using namespace Alpha::Engine;
        atlas = std::make_unique<FixedAtlas<3>>();
        std::ranges::sort(items, [](const Item& a, const Item& b) {
            if (a.h != b.h) return a.h > b.h;
            if (a.w != b.w) return a.w > b.w;
            return a.name < b.name;
        });
        for (auto& item : items) {
            if (!item.error.empty()) { ++failures; continue; }
            auto region = atlas->insert(TexturePage{item.pixels.data(), item.w, item.h, 1});
            if (region) {
                item.region = *region;
                occupied += item.w * item.h;
                rows[region->page] = std::max(rows[region->page], region->area.v + item.h);
            } else {
                item.error = region.error();
                ++failures;
            }
            std::vector<std::uint16_t>{}.swap(item.pixels);
        }
    }
    static bool supported(std::string_view name) {
        auto dot = name.rfind('.');
        if (dot == name.npos) return false;
        std::string ext(name.substr(dot));
        for (char& c : ext) if (c >= 'A' && c <= 'Z') c += 'a'-'A';
        return ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".bmp" || ext == ".atx";
    }
    void build(const std::filesystem::path& root, const AssetAudit& audit, AssetAudit::Key key,
               std::stop_token stop) {
        std::vector<bool> selected(audit.files.size(), key == AssetAudit::none);
        if (key != AssetAudit::none) {
            std::vector<AssetAudit::Key> pending{key};
            while (!pending.empty()) {
                auto i = pending.back();
                pending.pop_back();
                if (selected[i]) continue;
                selected[i] = true;
                for (auto dependency : audit.files[i].uses) pending.push_back(dependency);
            }
        }
        // Once the area exceeds all three pages it cannot be packed.
        // Continue collecting the unplaced names without decoding the rest.
        unsigned area{};
        for (auto i : audit.sizes) {
            if (stop.stop_requested()) return;
            if (!selected[i] || !supported(audit.files[i].path)) continue;
            if (area > 3 * 256 * 256) {
                Item item;
                item.name = audit.files[i].path;
                item.error = "Beyond 3-page capacity";
                items.push_back(std::move(item));
                continue;
            }
            auto& item = items.emplace_back(image(root,audit.files[i]));
            area += item.w*item.h;
        }
        pack();
    }
    unsigned bytes() const { return 512*(rows[0]+rows[1]+rows[2]); }
    Alpha::Engine::Status save(const std::filesystem::path& file) const {
        using namespace Alpha::Engine;
        if (!atlas || failures || !atlas->size()) return fail("Select a smaller source set");
        auto n = [](auto i) { return std::to_string(i); };
        std::string out = "#pragma once\n#include <Alpha/Contracts/RenderFrame.hpp>\nnamespace ProjectAtlas {\n";
        for (unsigned i=0; i<atlas->size(); ++i) {
            auto page = atlas->page(i);
            out += "alignas(4) inline constexpr std::uint16_t pixels" + n(i) + "[]{\n";
            for (unsigned p=0; p<rows[i]*256; ++p) {
                out += n(page.pixels[p]) + ",";
                if (p%24==23) out += '\n';
            }
            out += "};\n";
        }
        out += "inline constexpr Alpha::Engine::TexturePage pages[]{\n";
        for (unsigned i=0; i<atlas->size(); ++i)
            out += "{pixels"+n(i)+",256,"+n(rows[i])+",1},\n";
        out += "};\nstruct Part { unsigned page; Alpha::Engine::Sprite area; };\n";
        out += "consteval bool same(const char* a,const char* b) { while (*a && *a==*b) { ++a; ++b; } return *a==*b; }\n";
        out += "consteval Part find(const char* path) {\n";
        for (auto& item : items) {
            auto& r = item.region;
            out += "if (same(path,\"";
            for (unsigned char c : item.name) {
                // Never splice project text into a generated source token.
                if (c>=' ' && c<127 && c!='"' && c!='\\') out += char(c);
                else { out += '\\'; for (unsigned shift : {6,3,0}) out += char('0'+((c>>shift)&7)); }
            }
            out += "\")) return {"+n(r.page)+",{"+n(r.area.u)+","+n(r.area.v)+","+n(item.w)+","+n(item.h)+"}};\n";
        }
        out += "return {~0u,{}};\n}\n}\n";
        return createDocumentFile(file,out);
    }
};
}
