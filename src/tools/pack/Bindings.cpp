#include <Alpha/Contracts/IO.hpp>
#include <bit>
#include <cctype>
#include <cstring>
#include <map>
#include "Pack.hpp"

namespace pack {
namespace {
std::string symbol(View path) {
    if (path.starts_with("materials/")) path.remove_prefix(10);
    std::string name;
    bool separator = false;
    for (unsigned char c : path) {
        if (std::isalnum(c)) {
            if (separator && !name.empty()) name += '_';
            name += c;
            separator = false;
        } else
            separator = true;
    }
    if (name.empty() || !std::isalpha(name[0])) name = "asset_" + name;
    return name + "Material";
}

using Aliases = std::map<std::string, unsigned>;

void materialIndex(Alpha::IO::Writer& out, const Aliases& aliases) {
    if (aliases.empty()) return;
    const auto slots = std::bit_ceil(aliases.size() + aliases.size() / 2 + 1);
    std::vector<const Aliases::value_type*> table(slots);
    for (const auto& entry : aliases) {
        auto i = hash(entry.first) & (slots - 1);
        while (table[i]) i = (i + 1) & (slots - 1);
        table[i] = &entry;
    }
    const bool compact = std::ranges::all_of(aliases, [](const auto& entry) { return entry.second <= 0xffffu; });
    out << "    using Index = " << (compact ? "unsigned short" : "unsigned") << R"(;
    struct Entry { Index tag, id; const char* name; };
    static constexpr Entry table[]{
)";
    for (auto* e : table) {
        if (e) out << "        {" << (hash(e->first) >> 16) << "u," << e->second << "," << literal(e->first) << "},\n";
        else out << "        {},\n";
    }
    out << R"(    };
    constexpr unsigned mask = sizeof(table) / sizeof(*table) - 1;
    const unsigned key = fixed_detail::hash(name);
    for (auto i = key & mask; table[i].id; i = (i + 1) & mask)
        if (table[i].tag == (key >> 16) && !std::strcmp(name, table[i].name)) return table[i].id;
)";
}

void texturePaths(Alpha::IO::Writer& out, const Names& symbols, const std::vector<std::vector<unsigned>>& ids,
                  std::size_t count) {
    std::vector<const std::string*> paths(count + 1);
    for (unsigned i = 0; i < symbols.size(); ++i)
        for (auto id : ids[i]) paths[id] = &symbols[i];
    out << R"(inline const char* texturePath(unsigned id) {
    static constexpr const char* paths[]{
)";
    for (auto* symbol : paths) {
        if (symbol) out << "        " << *symbol << "::path,\n";
        else out << "        nullptr,\n";
    }
    out << R"(    };
    return id <= count ? paths[id] : nullptr;
}
)";
}

void models(Alpha::IO::Writer& out, const std::vector<Entry>& entries) {
    std::map<U32, std::vector<const Entry*>> groups;
    for (auto& e : entries)
        if (e.data && e.name.ends_with(".amodel"))
            groups[hash(View(e.name).substr(0, e.name.size() - 7))].push_back(&e);
    out << R"(template<class Visitor>
[[nodiscard]] inline Result<Asset<Model>> resolveModel(const char* key, [[maybe_unused]] Visitor&& visit) {
    if (key) switch (fixed_detail::hash(key)) {
)";
    for (auto& [h, files] : groups) {
        out << "    case " << h << "u:\n";
        for (auto* e : files)
            out << "        if (!std::strcmp(key, " << literal(View(e->name).substr(0, e->name.size() - 7))
                << "))\n            return visit.template operator()<" << dword(*e->data, 4) << ", "
                << dword(*e->data, 8) << ">(" << literal(e->name) << ");\n";
        out << "        break;\n";
    }
    out << "    }\n    return fail(\"Unknown packed model\");\n}\n";
}
}

std::string bindings(const std::vector<Entry>& entries) {
    Alpha::IO::Writer out;
    out << R"(#pragma once
#include <Alpha/Engine/GameMaterial.hpp>
#include <Alpha/Engine/FixedArchive.hpp>
#include <cstring>
#include <type_traits>
namespace Alpha::Engine::GameMaterials {
)";
    Aliases aliases;
    std::vector<Names> descriptions;
    std::vector<std::pair<std::string, Material>> materials;
    std::vector<std::vector<unsigned>> ids;
    std::map<unsigned, std::vector<std::pair<std::string, Names>>, std::greater<>> catalog;
    Names symbols;
    for (auto& e : entries) {
        context = e.name;
        if (lower(e.name).ends_with(".mat")) {
            auto m = describe(e.path);
            if (!m.components.empty()) catalog[m.components.size()].emplace_back(e.name, m.components);
            materials.emplace_back(e.name, std::move(m));
        } else if (e.name.ends_with(".amaterial")) {
            Bytes header(20, '\0');
            if (e.data)
                header = e.data->substr(0, 20);
            else if (!Alpha::IO::InputFile(e.path, Alpha::IO::binary).read(header.data(), 20))
                error("Short material header");
            auto w = word(header, 4), h = word(header, 6), colors = dword(header, 16);
            if ((!header.starts_with("AMT1") && !header.starts_with("AMT2") && !header.starts_with("AMT3")) ||
                !w || !h || w > 256 || h > 256 ||
                colors > (e.size - 20) / 4)
                error("Invalid material header");
            auto base = e.name.substr(0, e.name.size() - 10);
            auto ns = symbol(base);
            if (std::ranges::contains(symbols, ns)) error("Material identifier collision: " + ns);
            symbols.push_back(ns);
            auto source = e.textureSource();
            bool image = source == base;
            out << "namespace " << ns << " {\nusing Type = GameMaterial<" << w * h << ", " << colors
                << ">;\ninline constexpr char path[] = " << literal(e.name)
                << ";\ninline constexpr char source[] = " << literal(source) << R"(;
inline Result<Type*> get(auto& resources) { return resources.template load<Type>(path); }
inline Result<Type*> load(auto& resources, GameAssets& assets) {
    return resources.template load<Type>(assets, path);
}
}
)";
            descriptions.push_back({"m.texture = " + (image ? "key"s : ns + "::path") + ";"});
            aliases[source] = aliases[e.name] = descriptions.size();
            ids.push_back({unsigned(descriptions.size())});
        }
    }
    auto count = descriptions.size();
    for (auto& [name, m] : materials) {
        context = name;
        descriptions.push_back(std::move(m.lines));
        auto it = aliases.find(m.texture);
        if (it != aliases.end() && it->second <= count)
            ids[it->second - 1].push_back(descriptions.size());
        else {
            auto s = lower(m.texture);
            if (imageFile(s) || s.ends_with(".material.json") || s.ends_with(".amaterial"))
                error("Missing packed texture " + m.texture);
        }
        aliases[name] = descriptions.size();
    }
    out << R"(template<class Has> inline Result<const char*> match([[maybe_unused]] Has&& has) {
    const char* result = nullptr;
)";
    for (auto& [_, group] : catalog) {
        for (auto& [path, names] : group) {
            out << "    if (";
            for (unsigned i = 0; i < names.size(); ++i)
                out << (i ? " && " : "") << "has(" << literal(names[i]) << ")";
            out << ") {\n        if (result) return fail(\"Ambiguous materials, set Material.source explicitly\");\n"
                << "        result = " << literal(path) << ";\n    }\n";
        }
        out << "    if (result) return result;\n";
    }
    out << "    return result;\n}\ninline constexpr unsigned textureCount = " << count
        << ";\ninline constexpr unsigned count = " << descriptions.size() << R"(;
inline unsigned index(const char* name) {
    if (!name) return 0;
)";
    materialIndex(out, aliases);
    out << R"(    return 0;
}
inline bool contains(const char* key) { return index(key) != 0; }
inline bool isTexture(const char* key) {
    const auto id = index(key);
    return id && id <= textureCount;
}
template<class T> [[nodiscard]] Result<T> describe(const char* key) {
    T m{};
    switch (index(key)) {
)";
    int index = 0;
    for (auto& lines : descriptions) {
        out << "    case " << ++index << ":\n";
        for (auto& line : lines)
            out << "        " << line << '\n';
        out << "        break;\n";
    }
    out << R"(    default: return fail("Unknown material source");
    }
    if constexpr (requires { m.valid(); })
        if (!m.valid()) return fail("Invalid material or storage exceeded");
    return m;
}
template<class Visitor>
[[nodiscard]] inline Status resolve(const char* name, [[maybe_unused]] Visitor&& visitor) {
    switch (index(name)) {
)";
    for (unsigned i = 0; i < symbols.size(); ++i) {
        for (auto n : ids[i])
            out << "    case " << n << ":\n";
        out << "        return visitor.template operator()<" << symbols[i] << "::Type>(" << symbols[i] << "::path);\n";
    }
    out << "    }\n    return fail(\"Unknown material texture\");\n}\n";
    texturePaths(out, symbols, ids, descriptions.size());
    models(out, entries);
    return out.str() + "}\n";
}
}
