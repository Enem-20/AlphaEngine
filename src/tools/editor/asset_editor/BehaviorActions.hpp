#pragma once
#include "BehaviorProgram.hpp"

namespace Editor::Behavior {
// Generate the validation pass and the deferred side effect together. Failed
// writes (including widget lookup) leave all actions for this actor untouched.
struct Actions {
    std::string prepare, apply;
    static Actions forNode(const Node& n, int i) {
        const auto id = std::to_string(i);
        const auto value = [&](int j) { return "v" + std::to_string(n.inputs[j]); };
        auto a = value(0), b = value(1), c = value(2), target = "target" + id;
        int last = ops[n.op].pins - 1;
        auto guard = optionalPin(n.op, last) && n.inputs[last] >= 0 ? "bool(" + value(last) + ")" : "true";
        Actions result;
        auto& check = result.prepare;
        auto& commit = result.apply;
        const auto valid = [](const std::string& v) { return "__builtin_isfinite(float(" + v + "))"; };
        std::string trace = a;
        if (n.op == Store) {
            result.prefix = std::string(typeName(n.kind)) + " " + target + "{};";
            commit = "var_" + n.field + " = " + target + ";";
            check = "Alpha::Engine::Levels::assign(" + target + ", " + a + ")";
        } else if (n.op == Visible || n.op == Progress) {
            const auto address = *WidgetAddress::parse(n.field); // checked by Program::validate
            const auto kind = n.op == Visible ? "RectTransform" : "ProgressBar";
            check = valid(a);
            if (n.op == Progress) check += " && " + a + " >= 0 && " + a + " <= 1";
            auto lookup = "runtime.ui().widget(\"" + std::string(address.screen) + "\", \"" +
                          std::string(address.key) + "\")";
            const auto w = "widget" + id;
            result.prefix = "auto* " + w + " = " + guard + " ? " + lookup + " : nullptr;\n";
            result.prefix += "auto* " + target + " = " + w + " ? " + w + "->getComponent<Alpha::Engine::UI::" + kind +
                             ">() : nullptr;";
            check += " && " + target;
            commit = target + (n.op == Visible ? "->visible = " : "->value = ") + a + ";";
        } else {
            std::string type;
            if (n.op == Sound) {
                type = "AudioSource";
                check = a + " >= 0 && " + a + " <= 2";
                commit = target + ".volume = " + a + "; " + target + ".playing = true; ++" + target + ".trigger;";
            } else if (n.op == Animate) {
                type = "Animator";
                check = a + " >= 0 && " + a + " <= 4294967295. && " + valid(b);
                commit = target + ".clip = unsigned(" + a + "); " + target + ".speed = " + b + "; " + target +
                         ".playing = true; " + target + ".tree = false;";
            } else {
                type = n.op == Velocity2D ? "Physics::RigidBody2D" : "Physics::RigidBody3D";
                check = valid(a) + " && " + valid(b);
                commit = target + ".vx = " + a + "; " + target + ".vy = " + b + ";";
                if (n.op == Velocity3D) {
                    check += " && " + valid(c);
                    commit += " " + target + ".vz = " + c + ";";
                }
            }
            result.prefix = "auto& " + target + " = *object.getComponent<Alpha::Engine::" + type + ">();";
        }
        check = "if (" + guard + " && !(" + check + ")) return Alpha::Engine::fail(\"Invalid " + ops[n.op].title +
                " target or value at node " + std::to_string(i + 1) + "\");";
        commit = "if (" + guard + ") { " + commit + " trace.mark(" + id + ", " + trace + "); }";
        return result;
    }
    std::string prefix;
};
} // namespace Editor::Behavior
