#include "Check.hpp"
#include <Alpha/Engine/Authoring/ShaderExpression.hpp>

using namespace Alpha::Engine::Authoring::Shaders;

int main() {
    Graph graph;
    auto compile = [&](Text text) { return Expression{graph, text, {}, 0}.compile(); };
    const auto value = MUST(compile(Text{"2.5e-1+3", 6}));
    CHECK(graph.get(value)->values[0] == .25f);
    const auto sum = MUST(compile("2.5e-1+.5"));
    CHECK(graph.get(sum)->op == Op::Add);
    CHECK(graph.get(graph.get(sum)->inputs[1])->values[0] == .5f);
    for (Text invalid : {"0x1p2", "1e-100", "1e309", "1e+", ".", "\n1", "10001"})
        CHECK_ERROR(compile(invalid));
}
