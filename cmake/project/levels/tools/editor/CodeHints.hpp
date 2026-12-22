#pragma once

#include "EditorProject.hpp"
#include <fstream>
#include <map>

namespace Editor {
class CodeHints {
    std::map<std::string, std::string, std::less<>> functions_;
    void add(std::string_view signature) {
        auto left = signature.find('(');
        auto right = signature.find(')');
        if (left == signature.npos || right == signature.npos || left >= right) return;
        auto name = signature.substr(0, left);
        functions_.try_emplace(std::string(name.substr(0, name.find('<'))), signature.substr(0, right + 1));
    }
    void read(const std::filesystem::path& path) {
        std::ifstream stream(path);
        for (std::string line; std::getline(stream, line);)
            if (line.starts_with("function ")) add(std::string_view(line).substr(9));
    }

  public:
    void load(const std::filesystem::path& path, auto& words) {
        functions_.clear();
        auto ext = path.extension();
        if (ext == ".lua") {
            if (!project.build.empty()) {
                read(project.build / "lua/AlphaEngine.lua");
                read(project.build / "lua/GameScripts.lua");
            }
            if (!project.sdk.empty())
                read(std::filesystem::path(project.sdk) / "lib/cmake/AlphaEngine/scripts/LuaEngine.lua.in");
            if (path.parent_path().filename() == "editor") read(project.root / "tools/editor/Editor.lua");
            for (auto api :
                 {"ui:mount(root)", "ui:state(initial)", "ui:bind(deps, compute)", "ui:findObject(id)",
                  "self:getComponent(name)", "Update(dt)", "Start()", "Awake()"})
                add(api);
        } else if (ext == ".slang" || ext == ".slangh") {
            for (auto api : {"lerp(x, y, s)", "mul(x, y)", "dot(x, y)", "normalize(x)", "saturate(x)",
                             "clamp(x, min, max)", "Sample(sampler, location)"})
                add(api);
        } else if (ext != ".json" && ext != ".mat") {
            for (auto api :
                 {"createObject(name)", "getComponent<T>()", "addComponent<T>()", "start(Runtime&, Scenes&)",
                  "update(Runtime&, Scenes&, float, const Commands&)", "draw(Runtime&, Scenes&)"})
                add(api);
            words.insert({"Phase", "Resource", "Simulation", "Physics", "Animation", "Rendering", "between"});
        }
        for (const auto& [key, signature] : functions_) words.insert(key.substr(key.find_last_of(".:") + 1));
    }
    std::string_view signature(std::string_view key) const {
        auto it = functions_.find(key);
        return it == functions_.end() ? std::string_view{} : it->second;
    }
    bool complete(std::string_view owner, std::string_view prefix, auto& choices) const {
        if (owner.empty()) return false;
        auto it = functions_.lower_bound(owner);
        if (it == functions_.end() || !it->first.starts_with(owner)) return false;
        for (; it != functions_.end() && it->first.starts_with(owner); ++it) {
            auto name = std::string_view(it->first).substr(owner.size());
            if (name != prefix && name.starts_with(prefix)) choices.emplace_back(name);
        }
        return true;
    }
};
}
