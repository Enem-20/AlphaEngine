#pragma once

#include "GameBuildPlan.hpp"

namespace Editor {
class PlatformTree {
  public:
    struct Row {
        std::string path, id, title;
        int depth{};
        std::set<std::string> profiles;
        bool group() const { return id.empty(); }
        unsigned checked(const PlatformProfiles& model) const {
            return std::ranges::count_if(profiles, [&](const auto& key) { return model.builds.contains(key); });
        }
        void toggle(PlatformProfiles& model) const {
            const bool clear = checked(model) == profiles.size();
            for (auto& key : profiles) {
                if (clear)
                    model.builds.erase(key);
                else
                    model.builds.insert(key);
            }
        }
    };

  private:
    std::vector<Row> rows_;
    std::set<std::string> folded_;

  public:
    void rebuild(const PlatformProfiles& model, const GameBuildPlan& plan) {
        std::map<std::string, std::set<std::string>> groups;
        for (const auto& [id, profile] : model.profiles) {
            auto paths = model.target(id).groups;
            std::istringstream list(paths.empty() ? "other" : paths);
            for (std::string path; std::getline(list, path, ',');)
                groups["all/" + path].insert(id);
        }
        rows_.clear();
        rows_.push_back({"all", {}, "All"});
        std::map<std::string, unsigned> indices{{"all", 0}};
        for (auto& [path, ids] : groups) {
            std::vector<unsigned> parents{0};
            std::string prefix = "all";
            std::istringstream parts(path.substr(4));
            for (std::string part; std::getline(parts, part, '/');) {
                if (part.empty())
                    continue;
                prefix += "/" + part;
                auto [it, added] = indices.emplace(prefix, rows_.size());
                if (added) {
                    if (part == "playstation")
                        part = "PlayStation";
                    else if (part.front() >= 'a' && part.front() <= 'z')
                        part.front() -= 'a' - 'A';
                    rows_.push_back({prefix, {}, part, int(parents.size())});
                }
                parents.push_back(it->second);
            }
            for (auto& id : ids) {
                const auto& base = model.profiles.at(id).base;
                auto title = model.target(id).port.at("name");
                if (base != id)
                    title = id + " / " + title;
                auto& row = rows_.emplace_back(path, id, title, int(parents.size()));
                if (plan.recipes.at(base).error.empty()) {
                    row.profiles.insert(id);
                    for (auto parent : parents)
                        rows_[parent].profiles.insert(id);
                } else if (model.builds.contains(id))
                    row.profiles.insert(id);
            }
        }
    }
    bool folded(const Row& row) const { return folded_.contains(row.path); }
    void fold(const Row& row) {
        if (!folded_.erase(row.path))
            folded_.insert(row.path);
    }
    void expand() { folded_.clear(); }
    void visit(auto&& show) const {
        int depth = -1;
        for (const auto& row : rows_) {
            if (depth >= 0 && row.depth > depth)
                continue;
            depth = row.group() && folded(row) ? row.depth : -1;
            show(row);
        }
    }
};
}
