#include "Hints.hpp"
#include <charconv>

namespace Hints {
String typeName(String name) {
    String result;
    for (std::size_t i = 0; i < name.size(); ++i) {
        if (name.compare(i, 2, "::") == 0) {
            result += '.';
            ++i;
        } else if (name[i] == '.' || std::isalnum(static_cast<unsigned char>(name[i])) || name[i] == '_') result += name[i];
        else {
            char hex[4];
            auto end = std::to_chars(hex, hex + 4, static_cast<unsigned char>(name[i]), 16);
            result += "_" + String(hex, end.ptr) + "_";
        }
    }
    return result;
}
String valueName(String name) {
    auto type = typeName(name);
    return type.starts_with("Alpha.Engine.") ? type : "Alpha.Value." + type;
}

namespace {
String access(const String& key) { return identifier(key) ? "." + key : field(key); }

struct Signature {
    List params, args, results;
    String docs;
    bool operator==(const Signature&) const = default;

    Signature(const List& row, const String& owner = {}) {
        Names used{"self"};
        for (std::size_t i = 3; i < row.size(); ++i) {
            auto split = row[i].find(':');
            auto key = row[i].substr(0, split), kind = row[i].substr(split + 1);
            if (!identifier(key) || used.contains(key)) {
                key = "arg" + std::to_string(i - 2);
                while (used.contains(key)) key += '_';
            }
            used.insert(key);
            args.push_back(key);
            params.push_back(key + ": " + kind);
            docs += "---@param " + key + " " + kind + "\n";
        }
        auto result = row[2];
        bool checked = result.starts_with('?');
        if (checked) result.erase(0, 1);
        if (result.starts_with('@')) result = valueName(result.substr(1));
        if (result == "object") result = owner;
        if (result != "void") results.push_back(result + (checked ? "?" : ""));
        if (checked) results.push_back("string?");
        for (auto& type : results) docs += "---@return " + type + "\n";
    }

    String overload(const String& owner = {}) const {
        auto typed = params;
        if (!owner.empty()) typed.insert(typed.begin(), "self: " + owner);
        return "---@overload fun(" + join(typed) + ")" + (results.empty() ? "" : ": " + join(results)) + "\n";
    }
};
struct Functions {
    std::map<String, std::vector<Signature>> entries;
    void add(const String& name, Signature sig) {
        auto& group = entries[name];
        if (std::ranges::find(group, sig) == group.end()) group.push_back(std::move(sig));
    }
    String declare(const String& owner = {}) const {
        String out;
        for (auto& [name, group] : entries) {
            for (auto& sig : group | std::views::drop(1)) out += sig.overload(owner);
            auto args = group.front().args;
            bool indexed = name.contains('[');
            if (indexed && !owner.empty()) {
                args.insert(args.begin(), "self");
                out += "---@param self " + owner + "\n";
            }
            out += group.front().docs + (indexed ? name + " = function" : "function " + name) +
                   "(" + join(args) + ") end\n\n";
        }
        return out;
    }
};
}

String members(const String& owner, const Rows& rows, bool bound, const String& variable) {
    String out;
    Functions methods;
    for (auto& row : rows) {
        if (row.size() < 3) continue;
        auto& key = row[1];
        if (row[0] == "field") out += "---@field " + field(key) + " " + row[2] + "\n";
        if (row[0] == "method") methods.add(variable + (!bound && identifier(key) ? ":" + key : access(key)), row);
    }
    return out + "local " + variable + " = {}\n" + methods.declare(bound ? "" : owner);
}

String instance(const String& owner, const Rows& rows, bool bound) {
    return "do\n---@class " + owner + "\n" + members(owner, rows, bound, "object") + "end\n\n";
}

String scripts(const Records& records, bool module) {
    String out = module ? "-- AlphaLuaModule1\n" : "---@meta\n\ncpp = {}\n\n";
    String scope = module ? "Engine." : "";
    Functions functions;
    Names spaces;
    for (const auto& [header, rows] : records) {
        auto& kind = header[0];
        auto& name = header[1];
        if (kind == "value-type") {
            out += instance(valueName(name), rows, true);
            continue;
        }
        if (kind != "type" && kind != "function" && kind != "enum") continue;
        String dest = module ? "Engine" : "cpp";
        auto parts = split(name, '.');
        for (auto& part : parts) {
            dest += access(part);
            if (&part != &parts.back() && spaces.insert(dest).second) out += dest + " = {}\n";
        }
        if (kind == "function" && header.size() >= 3) functions.add(dest, header);
        if (kind == "enum") {
            out += "---@enum Alpha.Enum." + scope + name + "\n" + dest + " = {\n";
            for (auto& row : rows) if (row.size() >= 3) out += "    " + field(row[1]) + " = " + row[2] + ",\n";
            out += "}\n\n";
            if (module && name == "Key") out += "Key = Engine.Key\n";
        }
        if (kind == "type") {
            String owner = "Alpha.Native." + scope + name;
            out += instance(owner, rows) + "---@class Alpha.Factory." + scope + name + "\n";
            for (auto& row : rows) if (row.size() >= 3 && (row[0] == "constructor" || row[0] == "static")) {
                Signature sig(row, owner);
                functions.add(dest + access(row[1]), sig);
                if (row[0] == "constructor") out += sig.overload();
            }
            out += dest + " = {}\n\n";
        }
    }
    return out + functions.declare();
}
}
