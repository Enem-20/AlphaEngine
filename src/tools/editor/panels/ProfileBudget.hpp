#pragma once

#include "ProfileAnalysis.hpp"
#include <Alpha/Contracts/IO.hpp>
#include <cstdio>
#include <limits>
#include <span>

namespace Editor {
// A budget targets an exact metric and phase. Missing data must fail the
// check, especially when a device did not provide timing for a GPU pass.
struct ProfileBudget {
    using Analysis = ProfileAnalysis;
    using Capture = Analysis::Capture;
    using Value = Alpha::Json::Value;
    using Status = Alpha::Engine::Status;
    Analysis::Key key{Analysis::Page::CPU, {}, "Frame"};
    Analysis::Stat statistic{Analysis::Stat::P95};
    std::optional<double> growth{5.}, maximum;
    unsigned minimum{1};

    static constexpr std::string_view pages[]{"cpu","gpu","memory","bytes","calls","heap","jobs","network","timing"};
    static constexpr std::string_view stats[]{"p50","p95","p99","peak"};

    static Alpha::Engine::Result<ProfileBudget> parse(const Value& rule) {
        using Alpha::Engine::fail;
        ProfileBudget budget;
        auto* object = rule.getIf<Alpha::Json::Object>();
        if (!object) return fail("Expected a profile rule");
        for (const auto& [field, value] : *object) {
            auto* s = value.getIf<std::string>();
            if (field == "page" || field == "stat") {
                const std::span<const std::string_view> choices = field == "page" ?
                    std::span<const std::string_view>(pages) : std::span<const std::string_view>(stats);
                if (!s) return fail("Expected page or stat name");
                const auto match = std::ranges::find(choices, *s);
                if (match == choices.end()) return fail("Unknown profile page or statistic");
                if (field == "page") budget.key.page = Analysis::Page(match - choices.begin());
                else budget.statistic = Analysis::Stat(match - choices.begin());
            } else if (field == "name" || field == "phase") {
                if (!s || s->size() > 256 || std::ranges::any_of(*s, [](unsigned char c){ return c < 32; }))
                    return fail("Invalid profile label");
                (field == "name" ? budget.key.name : budget.key.phase) = *s;
            } else {
                double number = -1;
                if (auto* n = value.getIf<double>()) number = *n;
                if (auto* n = value.getIf<std::int64_t>()) number = double(*n);
                if (auto* n = value.getIf<std::uint64_t>()) number = double(*n);
                if (!(number >= 0 && number < 1e20)) return fail("Invalid budget threshold");
                if (field == "maximum") budget.maximum = number;
                else if (field == "growthPercent") budget.growth = number;
                else if (field == "minimumSamples" && number >= 1 && number <= 65536 && number == std::floor(number))
                    budget.minimum = unsigned(number);
                else return fail("Unknown profile rule field or invalid sample count");
            }
        }
        if (!rule.find("growthPercent")) budget.growth.reset();
        if (!budget.growth && !budget.maximum) return fail("Rule needs growthPercent or maximum");
        return budget;
    }

    Status evaluate(const Capture& a, const Capture& b) const {
        using Alpha::Engine::fail;
        if (a.incomplete || b.incomplete) return fail("Incomplete capture. Resolve omitted samples first");
        if (a.scene != b.scene || a.scope != b.scope) return fail("Different scenes or processes");
        const auto left = a.metrics.find(key), right = b.metrics.find(key);
        const auto title = std::string(pages[unsigned(key.page)]) + " " +
            (key.phase.empty() ? "" : key.phase + "/") + key.name + " " + std::string(stats[unsigned(statistic)]);
        if (right == b.metrics.end() || right->second.samples < minimum ||
            (growth && (left == a.metrics.end() || left->second.samples < minimum)))
            return fail(title + " missing or too few samples");
        auto limit = maximum.value_or(std::numeric_limits<double>::max());
        if (growth) limit = std::min(limit, left->second[statistic] * (1. + *growth / 100.));
        if (const auto observed = right->second[statistic]; observed > limit) {
            char detail[96];
            std::snprintf(detail, sizeof(detail), "  %.6g > %.6g", observed, limit);
            return fail(title + detail);
        }
        return {};
    }

    static Status check(const Capture& a, const Capture& b, const std::filesystem::path& rules = {}) {
        using Alpha::Engine::fail;
        if (rules.empty()) return ProfileBudget{}.evaluate(a, b);
        auto bytes = ProfileReader::readFile(rules);
        if (!bytes) return fail(bytes.error());
        auto doc = Alpha::Json::Codec{}.parse(*bytes);
        if (!doc) return fail(doc.error());
        auto* list = doc->getIf<Alpha::Json::Array>();
        if (!list || list->empty() || list->size() > 128) return fail("Expected 1 to 128 profile rules");
        for (const auto& value : *list) {
            auto rule = parse(value);
            if (!rule) return fail(rule.error());
            if (auto s = rule->evaluate(a,b); !s) return s;
        }
        return {};
    }
};

inline int checkProfile(int argc, char** argv) {
    if (argc < 4 || argc > 5) {
        Alpha::IO::err() << "Usage: AlphaEditor --check-profile baseline.json candidate.json [rules.json]\n";
        return 2;
    }
    auto baseline = ProfileReader::load(argv[2]), candidate = ProfileReader::load(argv[3]);
    if (!baseline || !candidate) {
        Alpha::IO::err() << (!baseline ? baseline.error() : candidate.error()) << '\n';
        return 2;
    }
    auto result = ProfileBudget::check(*baseline, *candidate, argc == 5 ? argv[4] : "");
    if (!result) { Alpha::IO::err() << result.error() << '\n'; return 1; }
    Alpha::IO::out() << "Profile budget passed\n";
    return 0;
}
}
