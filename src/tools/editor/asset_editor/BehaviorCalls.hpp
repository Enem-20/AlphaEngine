#pragma once
#include "BehaviorProgram.hpp"

namespace Editor::Behavior {
class Calls {
    const Program& p;
    static std::string invoke(const std::string& name, const Signature& s, const std::string& args) {
        std::string types = typeName(s.output);
        types += "(";
        for (auto& [type, key] : s.args) {
            if (types.back() != '(') types += ", ";
            types += typeName(type);
        }
        return "Alpha::Engine::Behavior::Function<" + types + ")>::invoke<&::Gameplay::GraphCalls::" + name + ">(" +
               args + ")";
    }

  public:
    explicit Calls(const Program& program) : p(program) {}
    std::string storage() const {
        if (p.scripts.empty()) return {};
        std::string text = "#if ALPHA_PORTABLE_LUA\n";
        for (auto& [path, id] : p.scripts) {
            auto index = std::to_string(id);
            text +=
                "    Alpha::Engine::Transform luaSelf" + index + "{};\n    Alpha::Engine::GameLua lua" + index + ";\n";
        }
        return text + "#endif\n";
    }
    std::string call(const Node& n, int i) const {
        const auto& s = *p.catalog.find(n.op, n.field);
        const auto id = std::to_string(i);
        std::string args, checked;
        for (unsigned j = 0; j < s.args.size(); ++j) {
            if (j) args += ", ";
            auto input = "v" + std::to_string(n.inputs[j]);
            if (s.args[j].first == Kind::Integer) {
                auto slot = "arg" + id + "_" + std::to_string(j);
                checked += "int " + slot + "{};\nif (!Alpha::Engine::Levels::assign(" + slot + ", " + input +
                           ")) return Alpha::Engine::fail(\"Graph integer argument out of range\");\n";
                input = slot;
            }
            args += std::string(typeName(s.args[j].first)) + "(" + input + ")";
        }
        std::string result = "const auto v" + id + " = ";
        if (n.op == Subgraph) return result + "::Gameplay::GraphCalls::sub_" + n.field + "(" + args + ");";
        if (n.op == Native) return checked + result + invoke(n.field, s, args) + ";";
        auto vm = std::to_string(p.scripts.at(s.file));
        auto source = "source" + id;
        std::string text = "#if ALPHA_PORTABLE_LUA\n"
                           "if (!lua" +
                           vm +
                           ".active()) {\n"
                           "    static constexpr unsigned char " +
                           source +
                           "[]{\n"
                           "#embed \"../graphs/" +
                           s.file +
                           "\"\n"
                           "    };\n"
                           "    if(auto status = lua" +
                           vm + ".open(reinterpret_cast<const char*>(" + source + "), sizeof(" + source + "), luaSelf" +
                           vm + "); !status) return status;\n}\n";
        if (!args.empty()) text += "const float args" + id + "[]{" + args + "};\n";
        text += "auto call" + id + " = lua" + vm + ".invoke(\"" + n.field + "\", " +
                (args.empty() ? "nullptr" : "args" + id) + ", " + std::to_string(s.args.size()) + ");\n";
        text += "if (!call" + id + ") return Alpha::Engine::fail(call" + id + ".error());\n" + result + "*call" + id +
                ";\n#else\n";
        auto* native = p.catalog.find(Native, n.field);
        if (native && native->numeric() && native->args.size() == s.args.size())
            text += result + invoke(n.field, *native, args) + ";\n";
        else
            text += "#error Enable Lua or provide a matching C++ @graph function for " + n.field + "\n";
        return text + "#endif";
    }
};
} // namespace Editor::Behavior
