#pragma once
#include <Alpha/Engine/Module.hpp>
#include <cstring>

namespace Alpha::Engine::LuaBindings {
inline NativeOp operation(NativeOp op) {
    switch (op) {
    case NativeOp::CheckedFunction: return NativeOp::Function;
    case NativeOp::CheckedMethod: return NativeOp::Method;
    case NativeOp::CheckedStatic: return NativeOp::Static;
    default: return op;
    }
}

struct Overloads {
    const NativeFunction* best{};
    int cost{};
    bool ambiguous{};
    bool checked{};
    bool invalid{};

    void consider(const NativeFunction* functions, std::size_t size, NativeOp op,
                  const char* name, const NativeValue* args, std::size_t count) {
        for (std::size_t i = 0; i < size; ++i) {
            const auto& f = functions[i];
            if (operation(f.op) != op || std::strcmp(f.name, name)) continue;
            checked |= f.op != op;
            if (invalid || f.arity != count) continue;
            const int score = f.score(args);
            if (score < 0) continue;
            if (!best || score < cost) {
                best = &f;
                cost = score;
                ambiguous = false;
            } else if (score == cost) ambiguous = true;
        }
    }
};
}
