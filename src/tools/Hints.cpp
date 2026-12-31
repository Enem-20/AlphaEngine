#include "Hints.hpp"
#include <Alpha/Contracts/IO.hpp>

namespace Hints {
namespace {
bool write(const fs::path& path, const String& data) {
    std::error_code ec;
    if (fs::exists(path, ec) && read(path) == data) return true;
    if (path.has_parent_path()) fs::create_directories(path.parent_path(), ec);
    Alpha::IO::OutputFile out(path, Alpha::IO::binary);
    out << data;
    out.close();
    if (!out) Alpha::IO::err() << "Cannot write " << path << '\n';
    return bool(out);
}

void replace(String& text, View marker, const String& value) {
    for (auto pos = text.find(marker); pos != text.npos; pos = text.find(marker, pos + value.size()))
        text.replace(pos, marker.size(), value);
}

struct Metadata {
    Names blocks;
    void scan(View data, bool assets = false) {
        constexpr View tag = "AlphaAPI1:";
        while (!data.empty()) {
            auto pos = data.find(tag);
            if (pos == data.npos) break;
            data.remove_prefix(pos + tag.size());
            auto kind = data.substr(0, std::min(data.find('\t'), std::size_t(12)));
            if (kind != "asset" && kind != "transform" && (assets || (kind != "component" &&
                kind != "enum" && kind != "type" && kind != "function" && kind != "value-type"))) continue;
            auto stop = std::min(data.find('\0'), data.find("\nAlphaAPI1:"));
            if (stop == data.npos) {
                blocks.emplace(data);
                break;
            }
            blocks.emplace(data.substr(0, stop));
            data.remove_prefix(stop + 1);
        }
    }

    bool objects(const String& listing, const String& binary) {
        bool lto{};
        for (auto path : split(read(listing), '\n')) {
            if (path.ends_with('\r')) path.pop_back();
            if (path.empty()) continue;
            auto data = read(path);
            if (data.empty()) { Alpha::IO::err() << "Missing metadata input " << path << '\n'; return false; }
            lto |= data.starts_with("BC") || data.contains(".gnu.lto_");
            scan(data);
        }
        if (lto && binary != "-") scan(read(binary));
        return true;
    }

    bool cache(const String& path, bool components) const {
        String data;
        for (auto& block : blocks) {
            if (components && !block.starts_with("component\t") && !block.starts_with("asset\t")) continue;
            data += "AlphaAPI1:" + block + '\0';
        }
        return write(path, data);
    }

    Records decode() const {
        Records records;
        std::map<String, Record> nested;
        for (auto& block : blocks) {
            Record* active{};
            for (auto& line : split(block, '\n')) {
                auto row = split(line, '\t');
                if (row.size() < 2) continue;
                if (row[0] == "value-type") {
                    auto& record = nested[row[1]];
                    record = {std::move(row), {}};
                    active = &record;
                } else if (!active) active = &records.emplace_back(std::move(row), Rows{});
                else active->members.push_back(std::move(row));
            }
        }
        for (auto& [_, record] : nested) records.push_back(std::move(record));
        return records;
    }
};

String transform(const Rows& rows) {
    List axes, params, types;
    String axisFields, vectors, setters, out, args, results;
    for (auto& row : rows) if (row[0] == "axis") {
        axes.push_back(row[1]);
        types.push_back("number");
        params.push_back(row[1] + ": number");
        axisFields += "---@field " + row[1] + " number\n";
        args += "---@param " + row[1] + " number\n";
        results += "---@return number " + row[1] + "\n";
    }
    for (auto& row : rows) if (row[0] == "vector" && row.size() >= 3) {
        out += results + "function self." + row[1] + "() end\n\n" + args +
               "function self." + row[2] + "(" + join(axes) + ") end\n\n";
        vectors += "---@field " + row[1] + " Alpha.Vec3\n";
        setters += "---@field " + row[2] + " fun(" + join(params) + ")\n";
    }
    return out + "---@class Alpha.Vec3\n" + axisFields +
        (axes.empty() ? "" : "---@overload fun(): " + join(types) + "\n") +
        "local Vec3 = {}\n\n---@class Alpha.Transform\n" + vectors + setters + "local Transform = {}";
}

String assets(String& text, std::map<String, Rows>& types) {
    String aliases, out;
    for (auto& [name, rows] : types) {
        auto pos = text.find("---@field type '" + name + "'\n");
        if (pos != text.npos) {
            auto local = text.find("\nlocal ", pos);
            if (local == text.npos) continue;
            auto variable = text.substr(local + 7, text.find(' ', local + 7) - local - 7);
            auto existing = text.substr(pos, local - pos);
            std::erase_if(rows, [&](auto& row) { return existing.contains("---@field " + row[1] + " "); });
            auto end = text.find('\n', local + 1);
            text.replace(local + 1, end - local, members("Alpha." + variable, rows, false, variable));
        } else {
            auto owner = "Alpha.Assets." + typeName(name);
            aliases += "|" + owner;
            out += "do\n---@class " + owner + " : Alpha.Resource\n---@field type " + quote(name) + "\n" +
                   members(owner, rows, false, "object") + "end\n\n";
        }
    }
    replace(text, "@ALPHA_ASSET_TYPES@", aliases);
    return out;
}

String engine(String text, Records native, const Records& scripts, const List& extra) {
    Metadata assetsMetadata;
    std::map<String, String> declarations;
    List roots;
    View mode;
    for (auto& arg : extra) {
        if (arg == "--components" || arg == "--asset-modules") mode = arg;
        else if (mode == "--components") declarations[fs::path(arg).stem().string()] = read(arg);
        else if (mode == "--asset-modules") assetsMetadata.scan(read(arg), true);
        else if (!arg.empty()) roots.push_back(arg);
    }
    std::map<String, Rows> resources;
    Rows axes;
    auto collect = [&](const Records& entries) {
        for (auto& [header, rows] : entries) {
            if (header[0] == "asset") resources[header[1]] = rows;
            if (header[0] == "transform") axes = rows;
        }
    };
    collect(native);
    collect(scripts);
    collect(assetsMetadata.decode());
    String out;
    std::map<String, unsigned> counts;
    Names reserved{"Transform"};
    Aliases aliases;
    for (auto& [h, rows] : native) {
        if (h[0] == "value-type") out += instance(valueName(h[1]), rows, true);
        if (h[0] == "component") ++counts[h[1]];
    }
    for (auto& [name, _] : declarations)
        if (!counts.contains(name)) {
            native.push_back({{"component", name}, {}});
            counts[name] = 1;
        }
    unsigned index{};
    for (auto& [h, rows] : native) {
        if (h[0] != "component") continue;
        auto& name = h[1];
        bool unique = counts[name] == 1;
        auto owner = "Alpha.Components." + (unique ? name : name + "_" + std::to_string(index));
        ++index;
        if (unique && declarations.contains(name))
            out += "do\n---@class " + owner + "\n" + declarations[name] + "end\n\n";
        else out += instance(owner, rows);
        if (reserved.insert(name).second && unique) aliases[owner].push_back(name);
        if (h.size() > 2 && reserved.insert(h[2]).second) aliases[owner].push_back(h[2]);
    }
    for (auto& [h, rows] : scripts) if (h[0] == "component" && reserved.insert(h[1]).second) {
        auto owner = "Alpha.Components." + h[1];
        out += instance(owner, rows, true);
        aliases[owner].push_back(h[1]);
    }
    out += luaScripts(roots, reserved, aliases);
    String names, keys, overloads, context;
    for (auto& [owner, literals] : aliases) {
        for (auto& key : literals) key = quote(key);
        names += "---@alias " + owner + ".Key " + join(literals, "|") + "\n";
        keys += "|" + owner + ".Key";
        auto dot = "---@overload fun(name: " + owner + ".Key): " + owner + "?\n";
        context += dot;
        overloads += "---@overload fun(self: Alpha.Self, name: " + owner + ".Key): " + owner + "?\n" + dot;
    }
    out += assets(text, resources);
    replace(text, "@ALPHA_TRANSFORM@", transform(axes));
    replace(text, "@ALPHA_COMPONENT_NAMES@", names);
    replace(text, "@ALPHA_COMPONENT_KEYS@", keys);
    replace(text, "@ALPHA_COMPONENT_OVERLOADS@", overloads);
    replace(text, "@ALPHA_CONTEXT_OVERLOADS@", context);
    return text + "\n" + out;
}

String services(const String& core, List modules) {
    String content = "---@meta\n-- AlphaEngine generated module API\nEngine = {}\nengine = Engine\n";
    Names settings;
    String fields;
    modules.insert(modules.begin(), core);
    for (auto& path : modules) {
        auto data = read(path);
        if (auto pos = data.find("-- AlphaLuaModule1\n"); pos != data.npos)
            content += data.substr(pos, data.find('\0', pos) - pos);
        if (path != core && fields.empty()) continue;
        constexpr View prefix = "-- AlphaLuaSettings1\n";
        for (auto pos = data.find(prefix); pos != data.npos; pos = data.find(prefix, pos)) {
            pos += prefix.size();
            auto record = data.substr(pos, data.find('\0', pos) - pos);
            if (record.starts_with("---@field ") && settings.insert(record).second) fields += record;
        }
    }
    constexpr View key = "---@class Alpha.Engine.Settings\n";
    if (auto pos = content.find(key); pos != content.npos) content.insert(pos + key.size(), fields);
    return content;
}
}
}

int hints(int argc, char** argv) {
    using namespace Hints;
    if (argc < 6) return 1;
    const String mode(argv[2]), input(argv[3]), binary(argv[4]), output(argv[5]);
    List extra(argv + 6, argv + argc);
    Metadata records, scripts;
    if (mode == "services") return !write(output, services(input, extra));
    if (mode == "components") {
        if (input != "-") records.scan(read(input));
        if (binary != "-") scripts.scan(read(binary));
    } else {
        if (mode == "compat") records.scan(read(input));
        else if (!records.objects(input, binary)) return 1;
        if (mode == "module" || mode == "compat")
            return !write(output, "R\"Alpha(" + Hints::scripts(records.decode(), true) + "\n)Alpha\"\n");
        if (!extra.empty() && !records.cache(extra[0], mode == "scripts")) return 1;
        if (mode == "scripts") return !write(output, Hints::scripts(records.decode(), false));
        if (extra.size() >= 2) {
            if (extra[1] != "-") scripts.scan(read(extra[1]));
            extra.erase(extra.begin(), extra.begin() + 2);
        }
    }
    auto text = read(argv[1]);
    if (text.empty()) return 1;
    return !write(output, engine(std::move(text), records.decode(), scripts.decode(), extra));
}
