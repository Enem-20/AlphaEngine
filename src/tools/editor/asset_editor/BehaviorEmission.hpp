#pragma once
#include "BehaviorProgram.hpp"

namespace Editor::Behavior {
// Emit only the instructions and state used by this graph. The generated code
// uses the normal phase scheduler, scene selection and property range checks.
class Emission {
    const Program& p;
    std::string out, commit;
    std::map<std::pair<int, std::string>, int> targets;
    std::string indent{"            "};
    void line(std::string code) { out += indent + code + "\n"; }
    static std::string suffix(int i) { return std::to_string(i); }
    static std::string value(int i) { return "v" + suffix(i); }
    std::string mark(int i) const { return "trace.mark(" + suffix(i) + ", " + value(i) + ");"; }

    static std::string number(float f) {
        char text[48];
        auto end = std::to_chars(text, text + sizeof text, f, std::chars_format::scientific);
        return std::string(text, end.ptr) + "f";
    }
    void setup() {
        std::string tick;
        bool first{};
        for (int i : p.order) {
            const Node& n = p.graph.nodes[i];
            if (n.op == OnStart) first = true;
            if (n.op == Every) {
                const auto id = suffix(i);
                out += "    std::uint16_t ticks" + id + "{};\n";
                tick += "        const bool pulse" + id + " = ++ticks" + id + " >= " + suffix(int(n.number)) +
                        ";\n"
                        "        if (pulse" +
                        id + ") ticks" + id + " = 0;\n";
            }
        }
        if (first) {
            out += "    bool firstUpdate{true};\n";
            tick += "        const bool entered = firstUpdate;\n        firstUpdate "
                    "= false;\n";
        }
        out += "    Alpha::Engine::Status update(Alpha::Engine::Runtime& runtime, "
               "Scenes& scenes, float dt) {\n";
        out += tick;
        if (p.peers)
            out += "        auto lookup = [&](auto source) -> "
                   "Alpha::Engine::GameObject* {\n"
                   "            unsigned index{};\n"
                   "            if (!Alpha::Engine::Levels::assign(index, source) || "
                   "index >= scenes.objectCount()) return nullptr;\n"
                   "            auto* target = scenes.object(runtime, index);\n"
                   "            return target && target->active() ? target : nullptr;\n"
                   "        };\n";
        out += "        return selection.each(scenes, runtime, [&](unsigned index, "
               "Alpha::Engine::GameObject& object) -> Alpha::Engine::Status {\n";
    }
    void peerLookup(int i, const Node& n) {
        const auto id = suffix(i);
        const auto& binding = p.fields.at(n.field);
        const int source = n.inputs[n.op == OtherWrite ? 1 : 0];
        auto [previous, first] = targets.emplace(std::make_pair(source, binding.type), i);
        if (!first) {
            line("auto* target" + id + " = target" + suffix(previous->second) + ";");
        } else if (p.graph.nodes[source].op == Index) {
            line("auto* target" + id + " = object.getComponent<Components::" + binding.type + ">();");
        } else {
            line("auto* object" + id + " = lookup(" + value(source) + ");");
            line("auto* target" + id + " = object" + id + " ? object" + id +
                 "->getComponent<Components::" + binding.type + ">() : nullptr;");
        }
    }
    std::string read(int i, const Node& n) const {
        const auto& binding = p.fields.at(n.field);
        std::string expr = "c_" + n.field;
        if (peer(n.op)) {
            const auto target = "target" + suffix(i);
            const auto field = target + "->" + binding.field;
            expr = "(" + target + " ? " + field + " : decltype(" + field + "){})";
        }
        return binding.integral ? "double(" + expr + ")" : expr;
    }
    void stage(int i, const Node& n) {
        const auto id = suffix(i), v = value(i);
        const auto target = "target" + id;
        const auto destination = n.op == OtherWrite ? target + "->" + p.fields.at(n.field).field : "c_" + n.field;
        const int condition = n.inputs[ops[n.op].pins - 1];
        std::string gate = n.op == OtherWrite ? target : "";
        if (condition >= 0) gate += (gate.empty() ? "" : " && ") + value(condition);
        const auto action = destination + " = " + v + ";\n" + indent + mark(i) + "\n";
        line("decltype(" + destination + ") " + v + "{};");
        if (!gate.empty()) {
            line("const bool write" + id + " = bool(" + gate + ");");
            line("if (write" + id + ") {");
            indent += "    ";
        }
        line("if (!Alpha::Engine::Levels::assign(" + v + ", " + value(n.inputs[0]) + "))");
        line("    return Alpha::Engine::fail(\"Invalid graph value for " + n.field + "\");");
        if (!gate.empty()) {
            indent.resize(indent.size() - 4);
            line("}");
            commit += indent + "if (write" + id + ") {\n" + indent + "    " + destination + " = " + v + ";\n" + indent +
                      "    " + mark(i) + "\n" + indent + "}\n";
        } else
            commit += indent + action;
    }
    void function(int i, const Node& n) {
        line("auto " + value(i) + " = [&](auto argument) {");
        indent += "    ";
        for (int index : p.order)
            if (p.closure[i] & p.locals & Program::bit(index)) emit(index);
        const auto result = value(n.inputs[0]);
        line("trace.mark(" + suffix(i) + ", " + result + ");");
        line("return " + result + ";");
        indent.resize(indent.size() - 4);
        line("};");
    }
    void emit(int i) {
        const auto& n = p.graph.nodes[i];
        std::string a = value(n.inputs[0]), b = value(n.inputs[1]), c = value(n.inputs[2]), v = value(i);
        if (peer(n.op)) peerLookup(i, n);
        std::string expr;
        switch (n.op) {
        case Read:
        case OtherRead:
            expr = read(i, n);
            break;
        case HasField:
            expr = "target" + suffix(i) + " != nullptr";
            break;
        case Constant:
            expr = number(n.number);
            break;
        case Seconds:
            expr = "dt";
            break;
        case Add:
            expr = a + " + " + b;
            break;
        case Subtract:
            expr = a + " - " + b;
            break;
        case Multiply:
            expr = a + " * " + b;
            break;
        case Greater:
            expr = a + " > " + b;
            break;
        case Equal:
            expr = a + " == " + b;
            break;
        case Less:
            expr = a + " < " + b;
            break;
        case Not:
            expr = "!" + a;
            break;
        case Choose:
            expr = a + " ? " + b + " : " + c;
            break;
        case OnStart:
            expr = "entered";
            break;
        case Every:
            expr = "pulse" + suffix(i);
            break;
        case Argument:
            expr = "argument";
            break;
        case Function:
            function(i, n);
            return;
        case Call:
            expr = a + "(" + b + ")";
            break;
        case Repeat:
            line("std::common_type_t<float, decltype(" + b + "), decltype(" + a + "(" + b + "))> " + v + " = " + b +
                 ";");
            line("for (unsigned step=0; step < " + suffix(int(n.number)) + "; ++step) " + v + " = " + a + "(" + v +
                 ");");
            line(mark(i));
            return;
        case Index:
            expr = "float(index)";
            break;
        case SceneSize:
            expr = "float(scenes.objectCount())";
            break;
        case Write:
        case OtherWrite:
            stage(i, n);
            return;
        default:
            return;
        }
        line("const auto " + v + " = " + expr + ";");
        line(mark(i));
    }

  public:
    explicit Emission(const Program& program) : p(program) {}
    Result<std::string> generate() {
        auto key = Program::signature(p.graph, p.name);
        if (!key) return fail(key.error());
        out = "#pragma once\n#include <Scenes.hpp>\n#include "
              "<Alpha/Engine/SceneApplication.hpp>\n"
              "#include <Alpha/Engine/BehaviorTrace.hpp>\n#include <type_traits>\n";
        for (const auto& path : p.headers) out += "#include \"" + path + "\"\n";
        out += "\nnamespace Gameplay {\nstruct " + p.name +
               "System {\n"
               "    static constexpr auto phase = Alpha::Engine::Game::Phase::" +
               phases[p.graph.phase] +
               ";\n"
               "    Scenes::Selection<Alpha::Engine::ComponentMatch::All";
        for (const auto& type : p.actors) out += ", Components::" + type;
        out += "> selection;\n";
        setup();
        line("Alpha::Engine::BehaviorTrace trace{0x" + *key + "ULL, index};");
        for (const auto& type : p.actors)
            line("auto& c_" + type + " = *object.getComponent<Components::" + type + ">();");
        for (int i : p.order)
            if (!(p.locals & Program::bit(i))) emit(i);
        out += commit + "            return {};\n        });\n    }\n};\n}\n";
        return "// Generated ECS graph " + p.name + " " + AssetFingerprint::hash(out) + "\n" + out;
    }
};
} // namespace Editor::Behavior
