#include "Check.hpp"
#include "../src/modules/renderer/GraphicsPlan.hpp"
#include <Alpha/Engine/SaveFile.hpp>

using namespace Alpha::Engine;
using namespace Alpha::Engine::Render;

namespace {
struct Fixture {
    std::string profile;
    std::string shader = MUST(readDocumentFile("fxaa.ashader"));
#if ALPHA_TEST_GRAPH
    std::string composite = MUST(readDocumentFile("composite.ashader"));
    std::string depth = MUST(readDocumentFile("shadow.ashader"));
    std::string split = MUST(readDocumentFile("split.compute.ashader"));
    std::string buffer = MUST(readDocumentFile("buffer.compute.ashader"));
    std::string readback = MUST(readDocumentFile("readback.compute.ashader"));
#endif
    std::uint64_t revision = 1, shaderRevision = 2;
    unsigned diagnostics{}, reads{};
    std::uint64_t epoch{1};

    Host services() {
        Host host{};
        host.context = this;
        host.log = [](void* ptr, const char*) noexcept { ++static_cast<Fixture*>(ptr)->diagnostics; };
        host.readResource = [](void* ptr, const char* path, Receive receive, void* out) noexcept {
            auto& r = *static_cast<Fixture*>(ptr);
            ++r.reads;
            const std::string_view name(path);
            if (name == "fxaa.ashader") receive(out, r.shader.data(), r.shader.size(), r.shaderRevision);
#if ALPHA_TEST_GRAPH
            else if (name == "composite.ashader") receive(out, r.composite.data(), r.composite.size(), 500);
            else if (name == "shadow.ashader") receive(out, r.depth.data(), r.depth.size(), 501);
            else if (name == "split.compute.ashader") receive(out, r.split.data(), r.split.size(), 502);
            else if (name == "buffer.compute.ashader") receive(out, r.buffer.data(), r.buffer.size(), 503);
            else if (name == "readback.compute.ashader") receive(out, r.readback.data(), r.readback.size(), 504);
#endif
            else if (name == "graphics.json" && !r.profile.empty())
                receive(out, r.profile.data(), r.profile.size(), r.revision);
            else if (name == "low.json") receive(out, "{}", 2, 90);
            else return false;
            return true;
        };
        return host;
    }
};

void revisionTests() {
    Fixture data;
    data.profile = R"({"effects":[{"shader":"fxaa"}]})";
    auto host = data.services();
    host.assetEpoch = [](void* p) noexcept { return static_cast<Fixture*>(p)->epoch; };
    GraphicsPlan plan;
    MUST(plan.refresh(host, false, {}));
    CHECK(data.reads == 2);
    const auto old = plan.style();
    for (int i = 0; i < 100; ++i) MUST(plan.refresh(host, false, {}));
    CHECK(data.reads == 2 && plan.style() == old);
    ++data.epoch;
    ++data.shaderRevision;
    MUST(plan.refresh(host, false, {}));
    CHECK(data.reads == 4 && plan.style() != old);
    CHECK(old->effects[0].program->version == 2);
    CHECK(plan.style()->effects[0].program->version == 3);
    MUST(plan.refresh(host, false, {}, "low.json"));
    CHECK(data.reads == 5 && plan.style()->effects.empty());
    MUST(plan.refresh(host, false, {}));
    CHECK(data.reads == 7 && plan.style()->effects.size() == 1);
    data.epoch = 0;
    MUST(plan.refresh(host, false, {}));
    MUST(plan.refresh(host, false, {}));
    CHECK(data.reads == 11);
}

void optionalEffects() {
    Fixture data;
    const auto host = data.services();
    GraphicsPlan plan;
    MUST(plan.refresh(host, false, {}));
    CHECK(!plan.style() && plan.framePass() == UINT32_MAX);
    data.profile = R"({
        "passes":[{},{"layer":"frame","space":"world"},{"layer":"frame","space":"screen"}],
        "effects":[{"shader":"missing","optional":true},{"shader":"fxaa","optional":true}]
    })";
    std::string shader;
    shader.swap(data.shader);
    MUST(plan.refresh(host, false, {}));
    MUST(plan.refresh(host, false, {}));
    CHECK(plan.framePass() == 2 && plan.style()->effects.empty() && data.diagnostics == 2);
    shader.swap(data.shader);
    ++data.shaderRevision;
    MUST(plan.refresh(host, false, {}));
    const auto valid = plan.style();
    CHECK(valid->effects.size() == 1 && valid->effects[0].name == "fxaa");
    MUST(plan.refresh(host, false, {}));
    CHECK(data.diagnostics == 2 && valid == plan.style());
    data.shader.clear();
    ++data.shaderRevision;
    MUST(plan.refresh(host, false, {}));
    CHECK(plan.style()->effects.empty() && data.diagnostics == 3);
    data.profile.clear();
    MUST(plan.refresh(host, false, {}));
    CHECK(!plan.style() && plan.framePass() == UINT32_MAX);
}

void graphTests() {
    Fixture data;
    const auto host = data.services();
    GraphicsPlan plan;
    auto apply = [&](std::string source) {
        data.profile = std::move(source);
        ++data.revision;
        return plan.refresh(host, false, {});
    };
    for (auto bad : {
        R"([{"target":"scene"}])",
        R"([{"target":"screen","input":"unknown"}])",
        R"([{"target":"screen","input":"screen"}])",
        R"([{"target":"x"},{"target":"x"},{"target":"screen","input":"x"}])",
        R"([{"target":"x","input":"b"},{"target":"b","input":"x"},{"target":"screen","input":"x"}])",
        R"([{"target":"x","scale":-1},{"target":"screen","input":"x"}])",
        R"([{"target":"x","textures":["x"]},{"target":"screen","input":"x"}])",
        R"([{"target":"x","textures":[]},{"target":"screen","input":"x"}])",
        R"([{"target":"x","camera":{},"cameraChannel":0},{"target":"screen","input":"x"}])",
        R"([{"target":"x","cameraChannel":-1},{"target":"screen","input":"x"}])",
        R"([{"target":"x","mask":3.5},{"target":"screen","input":"x"}])",
        R"([{"target":"x","resolution":[10,0]},{"target":"screen","input":"x"}])",
        R"([{"target":"x","camera":{"verticalFov":180}},{"target":"screen","input":"x"}])",
        R"([{"target":"x"},{"target":"screen","input":"x","scale":0.5}])",
        R"([{"target":"x"},{"target":"screen","inputs":["x","x"],"shader":"fxaa"}])",
        R"([{"target":"x"},{"target":"screen","input":"x","shader":"composite"}])"
    }) CHECK_ERROR(apply(std::string(R"({"passes":)") + bad + "}"));

    MUST(apply(R"({"passes":[
        {"target":"screen","input":"y","shader":"fxaa","name":"aa"},
        {"target":"y","input":"x","shader":"fxaa","scale":0.5},
        {"target":"x","input":"scene","shader":"fxaa","scale":0.5},
        {"target":"scene","scale":0.5,"draws":[{"layer":"back"},{"space":"world"}]},
        {"target":"unused","layer":"unused"}
    ]})"));
    {
        GraphicsPlan views;
        data.profile = R"({"passes":[
            {"target":"screen","input":"present"},
            {"target":"present","textures":["rear","map"],"cameraChannel":0,"mask":5},
            {"target":"map","cameraChannel":2,"resolution":[256,192]},
            {"target":"rear","cameraChannel":3,"mask":2}
        ]})";
        ++data.revision;
        MUST(views.refresh(host, false, {}));
        const auto& graph = *views.style()->graph;
        const auto& present = graph.nodes.at(2);
        CHECK(present.selectiveTextures && present.inputs.size() == 2);
        CHECK(graph.inputSlot(present, 0) != graph.inputSlot(present, 1));
        const auto& pass = views.passes()[present.firstPass];
        CHECK(pass.channel == 0 && pass.mask == 5);
        RenderTexture map{"map"}, other{"missing"};
        Quad q{};
        CHECK(pass.bind(q, &map) && q.renderTexture == 1);
        CHECK(!pass.bind(q, &other));
        q.visibility = 2;
        CHECK(!pass.bind(q, &map));
    }
    const auto old = plan.style()->graph;
    CHECK(old && old->nodes.size() == 4 && old->slots == 2);
    CHECK(old->nodes[0].target == "scene" && old->nodes[0].passCount == 2);
    CHECK(old->nodes[0].slot == old->nodes[2].slot && old->nodes[1].slot != old->nodes[0].slot);
    CHECK(old->nodes[2].level == 2 && old->nodes[2].extent.size(641, 359) == std::array{321u,180u});
    CHECK(old->nodes.back().slot == UINT32_MAX && !plan.passes()[2].matches("unused", true));
    CHECK(plan.style(false)->graph->nodes.size() == 2 && !plan.style(false)->graph->nodes.back().program);
    GraphicsProfile edit;
    MUST(edit.setEffectEnabled("x", false));
    MUST(edit.setEffectParams("aa", .1f, .2f, 8, .3f));
    auto changed = plan.style(edit);
    CHECK(changed == plan.style(edit) && changed->graph->nodes.size() == 3);
    CHECK(changed->graph->nodes[1].inputs[0] == 0 && changed->graph->nodes[2].params[3] == .3f);
    MUST(apply(R"({"passes":[{"target":"bad","input":"bad"}]})"));
    CHECK(data.diagnostics == 1 && plan.style()->graph == old);
#if ALPHA_TEST_GRAPH
    MUST(apply(R"({"passes":[
        {"target":"screen","shader":"composite.slang","inputs":{"glow":"b","albedo":"a"}},
        {"target":"b","input":"surface","shader":"fxaa"},
        {"target":"a","input":"surface","shader":"fxaa"},
        {"target":"surface","type":"scene","inputs":{"shadows":"z"}},
        {"target":"z","type":"depth","shader":"shadow","resolution":[256,256],"camera":{"position":[1,2,3]}}
    ]})"));
    auto graph = plan.style()->graph;
    CHECK(graph != old && graph->nodes.size() == 5);
    CHECK(graph->nodes[0].kind == GraphKind::Depth && graph->nodes[0].extent.size(800,400) == std::array{256u,256u});
    CHECK(plan.passes()[graph->nodes[0].firstPass].camera->position.y == 2);
    CHECK(graph->nodes[2].level == graph->nodes[3].level && graph->slots == 4);
    CHECK(graph->nodes[2].slot != graph->nodes[3].slot && graph->nodes[2].slot != graph->nodes[1].slot);
    CHECK(graph->nodes.back().inputs == std::vector<std::uint32_t>{3,2});
    const auto bypass = plan.style(false)->graph;
    CHECK(bypass->nodes.size() == 3 && bypass->nodes[0].kind == GraphKind::Depth);
    CHECK(!bypass->nodes[2].program && bypass->nodes[2].inputs[0] == 1);
#endif
}

#if ALPHA_TEST_GRAPH
void computeTests() {
    Fixture data;
    auto host = data.services();
    host.assetEpoch = [](void* p) noexcept { return static_cast<Fixture*>(p)->epoch; };
    ShaderLimits supported{.compute = true, .storageImages = 2, .storageBuffers = 1};
    data.profile = R"({"passes":[
        {"target":"screen","inputs":{"albedo":"rgb","glow":"luma"},"shader":"composite.slang"},
        {"type":"compute","targets":["rgb","luma"],"name":"split","inputs":{"albedo":"base"},
         "resolution":[321,191],"shader":"split.compute.slang","fallback":["shadow","shadow"]},
        {"target":"base"}
    ]})";
    GraphicsPlan plan;
    MUST(plan.refresh(host, true, supported));
    const auto graph = plan.style()->graph;
    CHECK(graph && graph->nodes.size() == 3 && graph->slots == 3);
    const auto& kernel = graph->nodes[1];
    CHECK(kernel.kind == GraphKind::Compute && kernel.program->localSize == std::array{8u, 8u, 1u});
    CHECK(kernel.program->computeInputs == std::vector<std::string>{"albedo"});
    CHECK(kernel.program->computeOutputs == std::vector<std::string>{"colors", "luminance"});
    CHECK(kernel.extra.size() == 1 && kernel.extra[0].target == "luma");
    CHECK(kernel.slot != kernel.extra[0].slot && kernel.extra[0].slot != graph->nodes[0].slot);
    CHECK(graph->inputSlot(graph->nodes.back(), 0) == kernel.slot);
    CHECK(graph->inputSlot(graph->nodes.back(), 1) == kernel.extra[0].slot);
    GraphicsProfile settings;
    MUST(settings.setEffectParams("split", 1, 2, 3, 4));
    CHECK(plan.style(settings)->graph->nodes[1].params[2] == 3);
    MUST(settings.setEffectEnabled("split", false));
    auto bypass = plan.style(settings)->graph;
    CHECK(bypass->nodes.size() == 2 && bypass->nodes.back().inputs == std::vector<std::uint32_t>{0,0});
    CHECK(bypass->nodes.back().inputOutputs.empty());

    ShaderLimits limited{.compute = true, .storageImages = 1};
    auto smallGroups = supported;
    smallGroups.computeInvocations = 32;
    MUST(plan.refresh(host, true, smallGroups));
    CHECK(plan.style()->graph->nodes[1].kind == GraphKind::Fullscreen);
    auto fewResources = supported;
    fewResources.computeResources = 2;
    MUST(plan.refresh(host, true, fewResources));
    CHECK(plan.style()->graph->nodes[1].kind == GraphKind::Fullscreen);
    for (bool vulkan : {true, false}) {
        MUST(plan.refresh(host, vulkan, vulkan ? limited : supported));
        const auto fallback = plan.style()->graph;
        CHECK(fallback->nodes.size() == 4 && fallback->nodes[1].kind == GraphKind::Fullscreen);
        CHECK(fallback->nodes[2].target == "luma" && fallback->nodes[1].target == "rgb");
        CHECK(fallback->nodes[3].inputs == std::vector<std::uint32_t>{1,2});
        CHECK(plan.style(settings)->graph->nodes.size() == 2);
        MUST(plan.refresh(host, true, supported));
        CHECK(plan.style()->graph->nodes[1].kind == GraphKind::Compute);
    }

    for (auto bad : {
        R"({"type":"compute","input":"base","targets":["x","x"],"shader":"split.compute"})",
        R"({"type":"compute","input":"base","targets":["x","screen"],"shader":"split.compute"})",
        R"({"type":"compute","input":"base","target":"x","shader":"split.compute"})",
        R"({"type":"compute","inputs":{"oops":"base"},"targets":["x","y"],"shader":"split.compute"})",
        R"({"type":"compute","input":"base","targets":["x","y"],"shader":"split.compute","fallback":"fxaa"})",
        R"({"type":"compute","input":"base","targets":["x","y"],"shader":"shadow"})",
        R"({"type":"compute","input":"base","target":"x","shader":"buffer.compute"})",
        R"({"type":"compute","input":"base","target":"x","shader":"readback.compute"})",
        R"({"type":"fullscreen","input":"base","target":"x","shader":"split.compute"})",
        R"({"type":"scene","targets":["x"]})"
    }) {
        GraphicsPlan broken;
        data.profile = std::string(R"({"passes":[{"target":"base"},)") + bad +
                       R"(,{"input":"x","target":"screen"}]})";
        ++data.revision;
        CHECK_ERROR(broken.refresh(host, true, supported));
    }

    data.profile = R"({"passes":[
        {"target":"base"},
        {"type":"compute","input":"base","targets":["a","b"],"shader":"split.compute"},
        {"type":"compute","input":"b","targets":["c","d"],"shader":"split.compute"},
        {"type":"compute","input":"d","targets":["e","f"],"shader":"split.compute"},
        {"target":"screen","input":"f"}
    ]})";
    ++data.revision;
    ++data.epoch;
    GraphicsPlan unsupported;
    CHECK_ERROR(unsupported.refresh(host, false, {}));
    MUST(plan.refresh(host, true, supported));
    const auto chain = plan.style()->graph;
    CHECK(chain->slots == 5 && chain->nodes[1].slot == chain->nodes[3].slot);
    CHECK(chain->nodes[2].slot != chain->nodes[1].slot);
    CHECK(chain->inputSlot(chain->nodes.back(), 0) == chain->nodes[3].extra[0].slot);
    CHECK(plan.style(false)->graph->nodes.size() == 2);
    MUST(settings.setEffectEnabled("e", false));
    const auto cut = plan.style(settings)->graph;
    CHECK(cut->inputSlot(cut->nodes.back(), 0) == cut->nodes[2].extra[0].slot);
    CHECK_ERROR(plan.refresh(host, false, {}));

    data.profile = R"({"passes":[
        {"target":"base"},
        {"type":"compute","input":"base","target":"scratch","shader":"buffer.compute","fallback":"shadow"},
        {"type":"compute","inputs":{"pixels":"scratch"},"target":"image","shader":"readback.compute","fallback":"shadow"},
        {"target":"screen","input":"image"}
    ]})";
    ++data.revision;
    ++data.epoch;
    GraphicsPlan buffers;
    MUST(buffers.refresh(host, true, limited));
    CHECK(buffers.style()->graph->nodes[1].kind == GraphKind::Fullscreen);
    CHECK(buffers.style()->graph->nodes[2].kind == GraphKind::Fullscreen);
    MUST(buffers.refresh(host, true, supported));
    const auto steps = buffers.style()->graph;
    CHECK(steps->nodes.size() == 4 && steps->nodes[1].bufferOutput(0) && steps->nodes[2].bufferInput(0));
    CHECK(!steps->nodes[2].bufferOutput(0) && steps->nodes[1].slot != steps->nodes[2].slot);
    CHECK(buffers.style(false)->graph->nodes.size() == 2);
    data.profile = R"({"passes":[
        {"target":"base"},
        {"type":"compute","input":"base","target":"scratch","shader":"buffer.compute"},
        {"target":"screen","input":"scratch"}
    ]})";
    ++data.revision;
    ++data.epoch;
    MUST(buffers.refresh(host, true, supported));
    CHECK(buffers.style()->graph == steps && data.diagnostics == 1);
}
#endif
}

int main() {
    revisionTests();
    optionalEffects();
    graphTests();
#if ALPHA_TEST_GRAPH
    computeTests();
#endif
    Fixture r;
    const auto host = r.services();
    GraphicsPlan plan;
    MUST(plan.refresh(host, false, {}));
    CHECK(plan.passes().size() == 1 && plan.passes()[0].matches("any", true));
    CHECK_ERROR(plan.refresh(host, false, {}, "../unsafe"));
    CHECK_ERROR(plan.refresh(host, false, {}, "missing.json"));
    for (auto bad : {"{", "[]", R"({"background":[0,0,2,1]})", R"({"passes":[{"space":"other"}]})",
                     R"({"passes":[{"material":"/absolute"}]})", R"({"effects":[{"shader":"../fxaa"}]})",
                     R"({"effects":[{"shader":"fxaa","params":[1,2]}]})", R"({"effects":[{}]})",
                     R"({"effects":[{"shader":"fxaa","optional":1}]})",
                     R"({"effects":[{"shader":"missing"}]})", R"({"unexpected":1})"}) {
        r.profile = bad;
        ++r.revision;
        CHECK_ERROR(plan.refresh(host, false, {}));
    }
    r.profile = R"({
        "background":[0.125,0,0,1],
        "passes":[{"layer":"sky","space":"screen"},{"space":"world"},{"enabled":false},{"layer":"hud"}],
        "effects":[{"name":"first","shader":"fxaa","params":[0.125,0.03125,8,1]},
                   {"shader":"missing","enabled":false},{"shader":"fxaa"}]
    })";
    ++r.revision;
    MUST(plan.refresh(host, false, {}));
    CHECK(plan.passes().size() == 3);
    CHECK(plan.passes()[0].matches("sky", false) && !plan.passes()[0].matches("sky", true));
    CHECK(!plan.passes()[0].matches("hud", false) && plan.passes()[1].matches("default", true));
    CHECK(plan.passes()[2].matches("hud", false));
    const auto old = plan.style();
    CHECK(old && old->effects.size() == 2 && old->effects[0].params[2] == 8);
    CHECK(plan.style(false)->effects.empty() && plan.style(false)->background == old->background);
    CHECK(old->background[0] == .125f);
    GraphicsProfile options;
    CHECK_ERROR(options.setEffectEnabled("", true));
    CHECK_ERROR(options.setEffectParams("first", 1, 2, 3, std::numeric_limits<float>::infinity()));
    MUST(options.setEffectEnabled("first", false));
    MUST(options.setEffectParams("fxaa", 1, 2, 3, .5f));
    const auto filtered = plan.style(options);
    CHECK(filtered && filtered->effects.size() == 1 && filtered->effects[0].params[3] == .5f);
    CHECK(filtered == plan.style(options) && plan.style()->effects[1].params[3] == 1);
    options.postProcessing = false;
    CHECK(plan.style(options)->effects.empty());
    options.postProcessing = true;
    MUST(plan.refresh(host, false, {}));
    CHECK(old == plan.style());

    std::string damaged = "incomplete";
    r.shader.swap(damaged);
    ++r.shaderRevision;
    MUST(plan.refresh(host, false, {}));
    MUST(plan.refresh(host, false, {}));
    CHECK(plan.style() == old && r.diagnostics == 1);
    r.shader.swap(damaged);
    ++r.shaderRevision;
    MUST(plan.refresh(host, false, {}));
    CHECK(old != plan.style() && old->effects[0].program->version == 2);
    CHECK(plan.style()->effects[0].program->version == r.shaderRevision);
    CHECK(plan.style(options)->effects[0].program->version == r.shaderRevision);
    options.resetEffect("fxaa");
    options.resetEffect("first");
    CHECK(plan.style(options) == plan.style());

    r.profile = "bad";
    ++r.revision;
    MUST(plan.refresh(host, false, {}));
    CHECK(r.diagnostics == 2 && plan.passes().size() == 3 && plan.style()->effects.size() == 2);
    r.profile = R"({"passes":[]})";
    ++r.revision;
    MUST(plan.refresh(host, false, {}));
    CHECK(plan.passes().empty() && plan.style()->effects.empty());
    MUST(plan.refresh(host, false, {}, "low.json"));
    CHECK(plan.passes().size() == 1);
    MUST(plan.refresh(host, false, {}));
    CHECK(plan.passes().empty());

    Snapshot frame(2);
    frame.shards[0].quads.push_back({.z = -100, .id = 1, .pass = 2});
    frame.shards[1].quads.push_back({.z = 100, .id = 2, .pass = 0});
    frame.shards[1].quads.push_back({.z = 0, .id = 3, .pass = 0});
    auto ordered = frame.collect();
    CHECK(ordered.size() == 3 && ordered[0].id == 3 && ordered[1].id == 2 && ordered[2].id == 1);
}
