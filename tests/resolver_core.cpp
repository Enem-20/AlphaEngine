#include "Check.hpp"
#include <Alpha/ResolverCore/ResolverCore.hpp>

struct View {
    int* speed{};
    int* untouched{};
};

int main() {
    Alpha::DependencyResolver resolver;
    Alpha::DependencyResolver::Bindings rules{{"car", {{"speed", "mps"}, {"untouched", ""}}}};
    MUST(resolver.replaceBindings(rules));
    CHECK_ERROR(resolver.replaceBindings({{"car", {{"", "bad"}}}}));
    CHECK(resolver.rules() == rules);
    View car;
    CHECK(!resolver.resolveDeferred(car, "car"));
    int value = 30;
    MUST(resolver.registerResource(value, "mps"));
    CHECK(resolver.pendingCount() == 0 && car.speed == &value && !car.untouched);
}
