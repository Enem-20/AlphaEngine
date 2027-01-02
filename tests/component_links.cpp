#include "Check.hpp"
#include <ComponentAccess.hpp>
#include <components/SceneComponents.hpp>
#include <Alpha/Engine/Runtime.hpp>
#include <algorithm>

using namespace Alpha::Engine;
using Gameplay::Components::Health;

int main(int, char** argv) {
    std::vector<Editor::ComponentSource> types;
    Editor::describeComponents(types);
    std::vector<Editor::ComponentSource> links;
    Editor::describeReferences(links);
    std::size_t next{};
    for (const auto& type : types) {
        if (type.objectReferences.empty()) continue;
        CHECK(next < links.size());
        const auto& link = links[next++];
        CHECK(link.value.type == type.value.type && link.objectReferences == type.objectReferences);
        CHECK(link.value.fields.empty() && link.choices.empty() && link.path.empty());
    }
    CHECK(next == links.size());
    auto find = [&](std::string_view name) -> const auto& {
        auto entry = std::ranges::find_if(types, [&](const auto& item) { return item.value.type == name; });
        CHECK(entry != types.end());
        return *entry;
    };
    const auto& health = find("Health");
    CHECK(health.componentReferences.size() == 1);
    CHECK(health.componentReferences.front().field == "ally" && health.componentReferences.front().type == "Health");
    CHECK(std::ranges::contains(health.objectReferences, std::string("target")));
    CHECK(std::ranges::contains(health.objectReferences, std::string("ally")));
    CHECK(!std::ranges::contains(health.objectReferences, std::string("hp")));
#if ALPHA_HAS_STATIC_REFLECTION
    const auto& tracking = find("Tracking");
    CHECK(tracking.componentReferences.size() == 2);
    CHECK(tracking.componentReferences[0].field == "focus.subject" && tracking.componentReferences[0].type == "Health");
    CHECK(tracking.componentReferences[1].field == "follow" && tracking.componentReferences[1].type == "Transform");
    CHECK(!std::ranges::contains(tracking.objectReferences, std::string("number")));
#endif
    auto runtime = MUST(Runtime::create({.workers = 1, .headless = true}, argv[0]));
    auto* actor = MUST(runtime.createObject("Controller"));
    auto* state = MUST(actor->addComponent<Health>());
    Levels::Property input{"ally", 501};
    CHECK(Editor::writeProperty(actor, health.value, input));
    CHECK(state->ally.id == 501);
    input.value = 0;
    CHECK(Editor::readProperty(actor, health.value, input) == 501);
    for (auto invalid : {-1., 1.5, 2147483648.}) {
        input.value = invalid;
        CHECK(!Editor::writeProperty(actor, health.value, input) && state->ally.id == 501);
    }
    input.value = 0;
    CHECK(Editor::writeProperty(actor, health.value, input) && !state->ally);
    MUST(runtime.destroyObject(actor->id()));
    MUST(runtime.shutdown());
}
