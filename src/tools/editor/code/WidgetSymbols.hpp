#pragma once

#include "EditorProject.hpp"
#include "../project/ProjectFileIndex.hpp"
#include "../asset_editor/WidgetParser.hpp"
#include <future>
#include <set>

namespace Editor {

class WidgetSymbols {
    using Path = std::filesystem::path;
    using Keys = std::set<std::string, std::less<>>;
    using Screens = std::map<std::string, Keys, std::less<>>;
    using Clock = std::chrono::steady_clock;
    struct Index {
        Path root;
        Screens screens;
    };
    Index current_;
    std::future<Index> pending_;
    Clock::time_point next_{};

    static void read(Screens& screens, const std::string& text, bool lua) {
        if (!text.contains("screen")) return;
        if (lua) {
            std::vector<WidgetParser::Node> nodes;
            if (!WidgetParser::parseLua(text, nodes)) return;
            auto literal = [&](const WidgetParser::Node& node, std::string_view field) -> std::string_view {
                auto it = node.fields.find(field);
                if (it == node.fields.end()) return {};
                const auto range = it->second;
                auto value = std::string_view(text).substr(range.begin, range.end - range.begin);
                if (value.size() < 3 || (value.front() != '\'' && value.front() != '"') ||
                    value.front() != value.back()) return {};
                return value.substr(1, value.size() - 2);
            };
            auto name = literal(nodes.front(), "screen");
            if (name.empty()) return;
            auto& keys = screens[std::string(name)];
            for (auto& node : nodes)
                if (auto id = literal(node, "id"); !id.empty()) keys.emplace(id);
            return;
        }
        auto document = Alpha::Json::Codec{}.parse(text);
        if (!document) return;
        auto name = document->find("screen");
        if (!name || !name->getIf<std::string>()) return;
        auto& keys = screens[*name->getIf<std::string>()];
        auto collect = [&](auto& self, const Alpha::Json::Value& node) -> void {
            if (auto id = node.find("id"); id && id->getIf<std::string>()) keys.insert(*id->getIf<std::string>());
            if (auto rows = node.find("children"); rows && rows->getIf<Alpha::Json::Array>())
                for (auto& child : *rows->getIf<Alpha::Json::Array>()) self(self, child);
        };
        collect(collect, *document);
    }
    static Index scan(Path root) {
        Index result{root};
        ProjectFileIndex files;
        if (!files.update(root / "assets/ui", {})) return result;
        files.each([&](const ProjectFileIndex::Entry& file) {
            auto ext = file.path.extension();
            if (ext == ".lua" || ext == ".json") {
                unsigned skipped{};
                std::string data;
                if (ProjectFileIndex::readRaw(file.path, data, skipped, {})) read(result.screens, data, ext == ".lua");
            }
            return true;
        });
        return result;
    }
public:
    static WidgetSymbols& shared() {
        static WidgetSymbols index;
        return index;
    }
    void refresh() {
        if (project.root.empty()) return;
        if (pending_.valid()) {
            if (pending_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
            current_ = pending_.get();
        }
        if (current_.root == project.root && Clock::now() < next_) return;
        next_ = Clock::now() + std::chrono::seconds(3);
        pending_ = std::async(std::launch::async, scan, project.root);
    }
    void complete(std::string_view screen, auto&& offer) {
        refresh();
        if (current_.root != project.root) return;
        if (screen.empty()) {
            for (const auto& [name, keys] : current_.screens) offer(name);
        } else if (auto it = current_.screens.find(screen); it != current_.screens.end()) {
            for (const auto& key : it->second) offer(key);
        }
    }
};
}
