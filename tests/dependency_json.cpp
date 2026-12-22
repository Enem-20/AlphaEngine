#include "Check.hpp"
#include <Alpha/Resolver/DependencyJson.hpp>

using namespace Alpha;

struct TaggedCodec {
    Json::Result<Json::Value> parse(std::string_view input) const {
        if (!input.starts_with('@')) return std::unexpected("Missing tag");
        return Json::Codec{}.parse(input.substr(1));
    }

    Json::Result<std::string> serialize(const Json::Value& value) const {
        auto result = Json::Codec{}.serialize(value);
        if (result) result->insert(0, 1, '@');
        return result;
    }
};

static_assert(!std::is_polymorphic_v<Json::Codec>);
static_assert(Json::ParsesJson<TaggedCodec> && Json::SerializesJson<TaggedCodec>);

int main() {
    DependencyResolver resolver;
    MUST(resolver.bind("car", "speed", "mps"));
    MUST(resolver.ignore("car", "driver"));
    DependencyResolver other;
    MUST(other.loadBindingsJson(MUST(resolver.saveBindingsJson())));
    CHECK(other.rules() == resolver.rules());
    CHECK_ERROR(other.loadBindingsJson(R"({"car":{"bad":""}})"));
    CHECK(other.rules() == resolver.rules());
    const auto plain = MUST(DependencyJson::save(resolver));
    MUST(DependencyJson::load(resolver, plain));
    TaggedCodec codec;
    const auto tagged = MUST(DependencyJson::save(resolver, {}, {}, codec));
    CHECK(tagged == "@" + plain);
    MUST(DependencyJson::load(resolver, tagged, {}, codec));
    auto rejected = DependencyJson::load(resolver, plain, {}, codec);
    CHECK(!rejected && rejected.error() == "Missing tag");
}
