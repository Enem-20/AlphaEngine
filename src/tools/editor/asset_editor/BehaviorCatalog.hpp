#pragma once
#include "EditorProject.hpp"
#include "BehaviorModel.hpp"
#include "ProjectChanges.hpp"
#include <set>

namespace Editor::Behavior {
struct Signature {
    std::string file;
    Kind output{Kind::Number};
    std::vector<std::pair<Kind, std::string>> args;
    std::vector<std::string> imports;
    bool ambiguous{};
    std::string describe() const {
        std::string text = typeName(output);
        text += "(";
        for (auto& [k, n] : args) {
            if (text.back() != '(') text += ", ";
            text += typeName(k);
        }
        return text + ")";
    }
    bool numeric() const {
        return output == Kind::Number && std::ranges::all_of(args, [](auto& a) { return a.first == Kind::Number; });
    }
};

// Index only explicit exports in project sources. Never load user code in the editor.
struct Catalog {
    using Key = std::pair<Op, std::string>;
    std::map<Key, Signature> functions;
    const Signature* find(Op op, const std::string& name) const {
        auto it = functions.find({op, name});
        return it == functions.end() || it->second.ambiguous ? nullptr : &it->second;
    }
    void add(Op op, std::string name, Signature sig) {
        auto [i, inserted] = functions.emplace(Key{op, std::move(name)}, std::move(sig));
        if (!inserted) i->second.ambiguous = true;
    }
    bool recursive(const std::string& name, const std::string& origin, std::set<std::string>& seen) const {
        if (name == origin) return true;
        if (!seen.insert(name).second) return false;
        auto* sig = find(Subgraph, name);
        if (!sig) return true;
        for (auto& dep : sig->imports)
            if (recursive(dep, origin, seen)) return true;
        return false;
    }
    static std::string_view trim(std::string_view s) {
        auto start = s.find_first_not_of(" \t\r");
        return start == s.npos ? std::string_view{} : s.substr(start, s.find_last_not_of(" \t\r") - start + 1);
    }
    void declaration(Op op, const std::string& file, std::string_view line) {
        auto token = [](std::string_view& s) {
            auto n = s.find_first_of(" \t(");
            auto result = s.substr(0, n);
            s = n == s.npos ? std::string_view{} : trim(s.substr(n));
            return result;
        };
        auto kind = [](std::string_view type) {
            if (type == "float") return Kind::Number;
            if (type == "bool") return Kind::Boolean;
            if (type == "int") return Kind::Integer;
            return Kind::None;
        };
        Signature sig{file};
        auto t = token(line);
        if (op == Native) {
            while (t == "inline" || t == "constexpr" || t == "static")
                t = token(line);
            sig.output = kind(t);
            if (sig.output == Kind::None) return;
        } else if (t != "function")
            return;
        std::string name(token(line));
        if (!identifier(name) || !line.starts_with('(')) return;
        auto end = line.find(')');
        if (end == line.npos) return;
        auto rest = trim(line.substr(1, end - 1));
        while (!rest.empty()) {
            auto comma = rest.find(',');
            auto part = trim(rest.substr(0, comma));
            auto type = op == Native ? kind(token(part)) : Kind::Number;
            if (!identifier(part) || type == Kind::None || sig.args.size() >= 3) return;
            sig.args.emplace_back(type, part);
            if (comma == rest.npos) break;
            rest = trim(rest.substr(comma + 1));
            if (rest.empty()) return;
        }
        add(op, name, std::move(sig));
    }
    void functionsIn(Op op, const std::string& file, std::string_view source) {
        bool exported = false;
        while (!source.empty()) {
            auto pos = source.find('\n');
            auto line = trim(source.substr(0, pos));
            if (exported) declaration(op, file, line);
            exported = line == (op == Native ? "// @graph" : "-- @graph");
            if (pos == source.npos) break;
            source.remove_prefix(pos + 1);
        }
    }
    static Catalog scan(const std::filesystem::path& src, ProjectFiles::Reader read = Editor::project.files().read) {
        Catalog c;
        namespace fs = std::filesystem;
        for (auto folder : {"graphs", "systems"}) {
            std::error_code ec;
            auto dir = src / folder;
            if (fs::canonical(dir, ec) != dir || ec) continue;
            for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
                auto file = it->path();
                auto key = file.stem().string();
                bool graph = dir.filename() == "systems";
                if (graph) {
                    if (file.extension() != ".json" || !key.ends_with(".ecs")) continue;
                    key.resize(key.size() - 4);
                } else if (file.extension() != ".hpp" && file.extension() != ".lua")
                    continue;
                if (!identifier(key) || !ProjectChanges::inside(src, file) || fs::file_size(file, ec) > 1024 * 1024 ||
                    ec)
                    continue;
                auto bytes = read(file);
                if (!bytes || bytes->size() > 1024 * 1024) continue;
                if (graph) {
                    auto g = Graph::parse(*bytes);
                    if (!g || !g->library()) continue;
                    Signature sig{key + ".graph.hpp", Kind::Number, {{Kind::Number, "Value"}}};
                    for (auto& node : g->nodes)
                        if (node.op == Subgraph) sig.imports.emplace_back(node.field);
                    c.add(Subgraph, key, std::move(sig));
                } else
                    c.functionsIn(file.extension() == ".hpp" ? Native : Script, file.filename().string(), *bytes);
            }
        }
        return c;
    }
};

inline int inputCount(const Node& n, const Signature* sig) {
    if (!external(n.op)) return ops[n.op].pins;
    return sig ? int(std::min(sig->args.size(), n.inputs.size())) : 0;
}
inline Kind resultKind(const Node& n, const Bindings& fields, const Catalog& catalog) {
    if (writes(n.op)) return Kind::None;
    if (n.op == Function) return Kind::Function;
    if (external(n.op)) {
        auto* sig = catalog.find(n.op, n.field);
        return sig ? sig->output : Kind::None;
    }
    if (n.op == OnStart || n.op == Every || n.op == Boolean || n.op == Equal || n.op == Less || n.op == Greater ||
        n.op == Not || n.op == HasField)
        return Kind::Boolean;
    if (n.op == Integer || n.op == Index || n.op == SceneSize) return Kind::Integer;
    if (n.op == Variable) return n.kind;
    if (usesField(n.op)) {
        auto it = fields.find(n.field);
        if (it != fields.end() && it->second.integral) return Kind::Integer;
    }
    return Kind::Number;
}
inline Kind inputKind(const Node& n, int pin, const Catalog& catalog) {
    if (external(n.op)) {
        auto* sig = catalog.find(n.op, n.field);
        return sig && unsigned(pin) < sig->args.size() ? sig->args[pin].first : Kind::None;
    }
    if (functionPin(n.op, pin)) return Kind::Function;
    if (optionalPin(n.op, pin) || n.op == Not || (n.op == Choose && pin == 0) || n.op == Visible) return Kind::Boolean;
    if (n.op == Store) return n.kind;
    if (n.op == Animate && pin == 0) return Kind::Integer;
    return Kind::Number;
}
inline bool accepts(const Node& n, int pin, Kind supplied, const Catalog& catalog) {
    const Kind expected = inputKind(n, pin, catalog);
    if (expected == Kind::None || supplied == Kind::None) return false;
    if (expected == supplied) return true;
    if (expected == Kind::Number && supplied == Kind::Integer) return true;
    // Legacy writes use checked numeric coercion and numeric truth tests.
    if ((n.op == Write || n.op == OtherWrite || optionalPin(n.op, pin)) && !external(n.op) &&
        supplied != Kind::Function)
        return true;
    return false;
}
} // namespace Editor::Behavior
