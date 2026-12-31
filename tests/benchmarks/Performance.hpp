#pragma once

#include <Alpha/Json/Json.hpp>

namespace performance {
using Alpha::Json::Object;
using Alpha::Json::Value;
using Alpha::Json::Result;
using Text = std::string_view;

struct Measurements {
    Object values;
    bool ps1Memory(Text report);
    bool ps1Probe(Text log);
    bool ps1Ecs(Text log);
    bool ps1Image(Text header, std::uintmax_t bytes);
    bool cartridge(Text header, std::uintmax_t bytes);
    bool memoryMap(Text layout);
    bool frames(Text output);
    bool components(Text output);
    bool archetypes(Text output);
    bool resources(Text output);
};

double number(const Value& value);
bool valid(const Object& metrics);
Result<std::vector<std::string>> compare(const Object& metrics, const Object& workload,
                                        const Value* baseline, double tolerance);
}
