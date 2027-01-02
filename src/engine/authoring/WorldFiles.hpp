#pragma once

#include <Alpha/Engine/Authoring/AssetInput.hpp>
#include <Alpha/Engine/Authoring/WorldBuilder.hpp>
#include <Alpha/Json/Json.hpp>
#include <Alpha/Contracts/IO.hpp>
#include <Alpha/Contracts/TextureBlocks.hpp>
#include <map>
#include <set>

namespace Alpha::Engine::Authoring {

struct WorldDependencies {
    struct Asset {
        std::string path;
        unsigned bytes{};
        bool texture{}, detail{};
    };
    std::vector<Asset> assets;
    std::vector<std::vector<unsigned>> regions;
    std::vector<std::pair<std::string, unsigned>> materials;
    struct Cost {
        std::uint64_t ram{}, vram{}, psRam{}, psVram{};
    };
    std::vector<Cost> costs;
    std::uint64_t largestRam{}, largestVram{}, largestPsRam{}, largestPsVram{};
    unsigned external{};
};

// Resolve material aliases once per document. Only image headers and model
// layout headers are needed to budget imported data, never decoded pixels.
class WorldFiles {
    struct Input {
        unsigned bytes{};
        bool texture{}, required{};
        std::set<unsigned> owners;
    };
    std::map<std::string, Input> inputs_;
    std::map<std::string, std::set<std::string>> materials_;
    std::set<std::string> external_;
    static unsigned measure(const std::filesystem::path& path, bool image) {
        Alpha::IO::InputFile stream(path, Alpha::IO::binary);
        unsigned char h[32]{};
        stream.read(reinterpret_cast<char*>(h), sizeof h);
        if (image && stream.gcount() >= texture_levels::headerSize) {
            if (const auto layout = texture_levels::inspect(h)) {
                std::error_code ec;
                const auto length = std::filesystem::file_size(path, ec);
                return !ec && length == texture_levels::headerSize + layout.size ? layout.storage() : 0;
            }
        }
        if (stream.gcount() < 26) return 0;
        auto word = [&](unsigned at, bool big = false) {
            unsigned result{};
            for (int i = 0; i < 4; ++i)
                result = (result << 8) | h[at + (big ? i : 3 - i)];
            return result;
        };
        auto checked = [](std::uint64_t bytes) { return bytes <= 0x40000000u ? unsigned(bytes) : 0u; };
        if (!image) {
            if (word(0) != 0x314f4d41u || !word(4) || !word(8) || word(8) % 3) return 0;
            const unsigned bytes = checked(32ull * word(4) + 4ull * word(8));
            stream.seekg(0, Alpha::IO::end);
            return stream.tellg() == std::int64_t(bytes + 12) ? bytes : 0;
        }
        auto pixels = [&](unsigned w, unsigned height) {
            return w <= 65536 && height <= 65536 ? checked(4ull * w * height) : 0u;
        };
        auto format = imageExtension({reinterpret_cast<const char*>(h), sizeof h});
        if (format == ".png" && word(12, true) == 0x49484452) return pixels(word(16, true), word(20, true));
        if (format == ".bmp") return pixels(word(18), std::min(word(22), 0u - word(22)));
        if (format != ".jpg") return 0;
        stream.seekg(2);
        auto read = [&]() {
            const int hi = stream.get();
            return hi * 256 + stream.get();
        };
        for (int n = 0; n < 1024 && stream && stream.get() == 255; ++n) {
            int tag = stream.get();
            while (tag == 255 && stream)
                tag = stream.get();
            int size = read();
            if (size < 2 || tag == 0xda || tag == 0xd9) break;
            if (tag >= 0xc0 && tag <= 0xcf && tag != 0xc4 && tag != 0xc8 && tag != 0xcc && size >= 8) {
                stream.get();
                const int height = read(), width = read();
                return stream ? pixels(width, height) : 0;
            }
            stream.seekg(size - 2, Alpha::IO::cur);
        }
        return 0;
    }
    Status add(const std::filesystem::path& root, const std::string& key, unsigned owner, bool texture, bool detail = false) {
        if (key.empty()) return {};
        if (texture && (key.ends_with(".mat") || key.ends_with(".material.json"))) {
            auto [it, newKey] = materials_.try_emplace(key);
            if (newKey) {
                auto path = assetDependency(root, key, false);
                if (!path) return fail("Cannot resolve material " + key);
                auto source = assetBytes(*path, 4u << 20);
                if (!source) return fail("Cannot read material " + key);
                auto json = Alpha::Json::Codec{}.parse(*source);
                if (!json) return fail("Invalid material " + key);
                if (auto* value = json->find("texture"); value && value->getIf<std::string>())
                    it->second.insert(*value->getIf<std::string>());
                if (auto* params = json->find("parameters"); params && params->getIf<Alpha::Json::Object>())
                    for (const auto& [_, value] : *params->getIf<Alpha::Json::Object>())
                        if (auto* path = value.getIf<std::string>()) it->second.insert(*path);
            }
            for (const auto& path : it->second)
                if (auto s = file(root, path, owner, true, false); !s) return s;
            return {};
        }
        return file(root, key, owner, texture, detail);
    }
    Status file(const std::filesystem::path& root, const std::string& key, unsigned owner, bool texture, bool detail) {
        if (key.empty()) return {};
        if (external_.contains(key)) return {};
        auto [it, inserted] = inputs_.try_emplace(key);
        if (inserted) {
            auto path = assetDependency(root, key, false);
            if (!path) return fail("Cannot resolve world asset " + key);
            it->second.texture = texture;
            it->second.bytes = measure(*path, texture);
            if (!it->second.bytes) {
                // Source formats with custom decoders stay under application ownership.
                external_.insert(key);
                inputs_.erase(it);
                return {};
            }
        }
        if (it->second.texture != texture) return fail("World asset type mismatch");
        it->second.required |= !detail;
        it->second.owners.insert(owner);
        return {};
    }

  public:
    Status inspect(const std::filesystem::path& assets, const auto& scene) {
        inputs_.clear();
        external_.clear();
        materials_.clear();
        for (const auto& object : scene.objects) {
            if (auto s = add(assets, object.material, object.id, true); !s) return s;
            std::string medium, distant;
            bool needsBase = false;
            for (const auto& part : object.components) {
                if (part.type == "MeshCollider3D" || part.type == "SkinnedMeshRenderer") needsBase = true;
                if (part.type == "CharacterLod" || part.type == "SkinnedMeshRenderer") {
                    const auto name = part.type == "CharacterLod" ? "impostorMaterial" : "material";
                    for (const auto& field : part.fields)
                        if (field.name == name && field.text)
                            if (auto s = add(assets, *field.text, object.id, true); !s) return s;
                }
                if (part.type == "Primitive3D")
                    if (auto s = add(assets, part.material, object.id, true); !s) return s;
                if (part.type == "MeshLod")
                    for (const auto& field : part.fields) {
                        if (!field.text) continue;
                        if (field.name == "medium") medium = *field.text;
                        if (field.name == "distant") distant = *field.text;
                    }
            }
            // Optional levels may be evicted only if the coarsest drawable is
            // available. A mandatory consumer anywhere in the map overrides it.
            if (auto s = add(assets, distant, object.id, false); !s) return s;
            const bool hasDistant = !distant.empty() && inputs_.contains(distant);
            if (auto s = add(assets, medium, object.id, false, hasDistant); !s) return s;
            const bool fallback = distant.empty() ? inputs_.contains(medium) : hasDistant;
            if (auto s = add(assets, object.model, object.id, false, fallback && !needsBase); !s) return s;
        }
        return {};
    }

    WorldDependencies partition(const WorldBake& bake) const {
        WorldDependencies output;
        output.external = unsigned(external_.size());
        output.regions.resize(bake.regions.size());
        std::map<unsigned, unsigned> byId;
        for (unsigned i = 0; i < bake.regions.size(); ++i)
            for (auto id : bake.regions[i].objects)
                byId[id] = i;
        for (const auto& [path, value] : inputs_) {
            if (!std::ranges::all_of(value.owners, [&](unsigned id) { return byId.contains(id); })) continue;
            const auto key = unsigned(output.assets.size());
            output.assets.push_back({path, value.bytes, value.texture, !value.required});
            for (auto id : value.owners) {
                auto& keys = output.regions[byId.at(id)];
                if (keys.empty() || keys.back() != key) keys.push_back(key);
            }
        }
        for (const auto& [material, textures] : materials_)
            for (const auto& path : textures) {
                auto it = std::ranges::lower_bound(output.assets, path, {}, &WorldDependencies::Asset::path);
                if (it != output.assets.end() && it->path == path)
                    output.materials.emplace_back(material, unsigned(it - output.assets.begin()));
            }
        for (const auto& keys : output.regions) {
            std::uint64_t ram = 0, vram = 0, ps = 0, psVideo = 0, transfer = 0;
            for (auto key : keys) {
                const auto& asset = output.assets[key];
                vram += asset.bytes;
                ps += asset.texture ? asset.bytes / 2 : asset.bytes;
                psVideo += asset.texture ? asset.bytes / 2 : 0;
                transfer = std::max(transfer, std::uint64_t(asset.bytes) + 32);
            }
            ram = vram + transfer;
            if (transfer) ps += ((transfer + 2043 + 2043) / 2044) * 2048;
            output.costs.push_back({ram,vram,ps,psVideo});
            output.largestRam = std::max(output.largestRam, ram + std::uint64_t(output.assets.size()) * 4);
            output.largestVram = std::max(output.largestVram, vram);
            output.largestPsRam = std::max(output.largestPsRam, ps + std::uint64_t(output.assets.size()) * 12);
            output.largestPsVram = std::max(output.largestPsVram, psVideo);
        }
        return output;
    }
};
} // namespace Alpha::Engine::Authoring
