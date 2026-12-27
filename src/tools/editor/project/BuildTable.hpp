#pragma once

#include "BuildReport.hpp"
#include <algorithm>
#include <array>

namespace Editor {
class BuildTable {
    using Row = std::array<std::string, 7>;
    static Row cells(const BuildResult& result) {
        Row row{result.label, result.error.empty() ? "OK" : "FAILED", "-", "-", "-", "-", "-"};
        if (result.memory) {
            const auto& ram = *result.memory;
            row[2] = BuildMemory::kibValue(ram.used);
            row[3] = BuildMemory::kibValue(ram.free());
            row[4] = BuildMemory::kibValue(ram.total);
            row[5] = BuildMemory::kibValue(ram.reserve);
            row[6] = ram.free() >= ram.reserve ? BuildMemory::kibValue(ram.free() - ram.reserve)
                                               : "-" + BuildMemory::kibValue(ram.reserve - ram.free());
        }
        return row;
    }

  public:
    static std::string format(const BuildReport& report) {
        if (report.empty()) return {};
        const bool memory = std::ranges::any_of(report, [](const auto& r) { return r.memory.has_value(); });
        std::vector<Row> rows;
        rows.reserve(report.size() + 1);
        rows.push_back({"Target / profile", "Status", "Used", "Free", "Total", "Reserve", "Margin"});
        for (const auto& result : report) rows.push_back(cells(result));
        const auto count = memory ? rows.front().size() : 2;
        std::array<std::size_t, std::tuple_size_v<Row>> widths{};
        for (const auto& row : rows)
            for (std::size_t i = 0; i < count; ++i)
                widths[i] = std::max(widths[i], row[i].size());
        std::string text = memory ? "Build results    RAM after linking (KiB)" : "Build results";
        for (const auto& row : rows) {
            text += '\n';
            for (std::size_t i = 0; i < count; ++i) {
                if (i) text += "  ";
                auto padding = widths[i] - row[i].size();
                if (i >= 2) text.append(padding, ' ');
                text += row[i];
                if (i < 2 && i + 1 < count) text.append(padding, ' ');
            }
        }
        return text;
    }
};
}
