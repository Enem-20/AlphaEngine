#pragma once

#include "EditorProject.hpp"
#include <Alpha/Contracts/Reflection.hpp>
#include <Alpha/Engine/Runtime.hpp>
#include <vector>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <Alpha/Engine/GameUI.hpp>

namespace Editor {
class CodeHints {
    std::map<std::string, std::string, std::less<>> functions_;
    bool runtime_{};
    mutable std::size_t resolvedAt_{};
    mutable unsigned resolvedRevision_{};
    mutable std::string resolvedName_;
    mutable bool resolvedRuntime_{};
    static const auto& runtimeApi() {
        static const auto api = [] {
            CodeHints catalog;
            catalog.loadRuntime();
            return catalog.functions_;
        }();
        return api;
    }
    void loadRuntime() {
#if ALPHA_HAS_STATIC_REFLECTION
        static constexpr auto methods = [] consteval {
            using namespace std::meta;
            std::vector<const char*> entries;
            for (auto member : members_of(^^Alpha::Engine::Runtime, access_context::unprivileged())) {
                if (!has_identifier(member) || !is_public(member)) continue;
                if (is_function_template(member)) {
                    entries.push_back(std::define_static_string(
                        std::string("runtime.") + std::string(identifier_of(member)) + "<...>(...)"));
                    continue;
                }
                if (!is_function(member) || is_static_member(member) || is_deleted(member)) continue;
                std::string signature = "runtime.";
                signature += identifier_of(member);
                signature += '(';
                for (auto param : parameters_of(member)) {
                    if (signature.back() != '(') signature += ", ";
                    signature +=
                        has_identifier(param) ? identifier_of(param) : display_string_of(type_of(param));
                }
                signature += ')';
                entries.push_back(std::define_static_string(signature));
            }
            return std::define_static_array(entries);
        }();
        for (auto method : methods) add(method);
#else
        for (auto method : {"runtime.draw()", "runtime.ui()", "runtime.audio()", "runtime.input(port)",
                            "runtime.resources()", "runtime.createObject(name)", "runtime.findObject(id)",
                            "runtime.destroyObject(id)", "runtime.windows()", "runtime.requestQuit()"})
            add(method);
#endif
    }

  public:
    void enableRuntime() { runtime_ = true; }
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

    void exportNames(auto& words) const {
        for (const auto& [key, signature] : functions_) words.insert(key.substr(key.find_last_of(".:") + 1));
    }
    std::string_view owner(std::string_view key, std::string_view preceding, unsigned revision) const {
        if (!runtime_ || !key.ends_with('.') || key == "runtime." || key == "canvas." || key == "tree.") return key;
        if (key == "." && preceding.ends_with("ui()")) return "canvas.";
        if (key.size() < 2) return key;
        if (revision != resolvedRevision_ || resolvedAt_ != preceding.size() || resolvedName_ != key) {
            resolvedName_ = key;
            resolvedAt_ = preceding.size();
            resolvedRevision_ = revision;
            resolvedRuntime_ = declaredRuntime(key, preceding);
        }
        return resolvedRuntime_ ? std::string_view{"runtime."} : std::string_view{};
    }
    static bool declaredRuntime(std::string_view key, std::string_view preceding) {
        key.remove_suffix(1);
        auto isWord = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; };
        for (auto end = preceding.size(); end;) {
            auto pos = preceding.rfind(key, end - 1);
            if (pos == preceding.npos) break;
            end = pos;
            if (pos + key.size() < preceding.size() && isWord(preceding[pos + key.size()])) continue;
            auto prefix = preceding.substr(0, pos);
            auto last = prefix.find_last_not_of(" \t\r\n&");
            if (last == prefix.npos || last + 1 == pos) continue;
            prefix = prefix.substr(0, last + 1);
            if (prefix.ends_with("Runtime") && (prefix.size() == 7 || !isWord(prefix[prefix.size() - 8])))
                return true;
        }
        return {};
    }
    std::string_view signature(std::string_view key) const {
        const auto& catalog = runtime_ && key.starts_with("runtime.") ? runtimeApi() : functions_;
        auto it = catalog.find(key);
        return it == catalog.end() ? std::string_view{} : it->second;
    }
    bool complete(std::string_view owner, std::string_view prefix, auto& choices) const {
        if (owner.empty()) return false;
        const auto& catalog = runtime_ && owner == "runtime." ? runtimeApi() : functions_;
        auto it = catalog.lower_bound(owner);
        if (it == catalog.end() || !it->first.starts_with(owner)) return false;
        for (; it != catalog.end() && it->first.starts_with(owner); ++it) {
            auto name = std::string_view(it->first).substr(owner.size());
            if (name != prefix && name.starts_with(prefix)) choices.emplace_back(name);
        }
        return true;
    }
};
}
