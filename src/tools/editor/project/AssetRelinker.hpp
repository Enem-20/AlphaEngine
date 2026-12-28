#pragma once

#include <Alpha/Contracts/Result.hpp>
#include <Alpha/Engine/Authoring/JsonSource.hpp>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <string_view>
#include <vector>

namespace Editor {
class AssetRelinker {
    using Text = std::string_view;
    using Path = std::filesystem::path;
    using Span = Alpha::Engine::Authoring::JsonSource::Span;
    using Result = Alpha::Engine::Result<std::string>;
    std::map<std::string, std::string, std::less<>> index_;

    static Path path(Text value) {
        return Path(std::u8string(value.begin(), value.end()));
    }
    static std::string utf8(const Path& value) {
        auto bytes = value.generic_u8string();
        return {bytes.begin(), bytes.end()};
    }
    static Text trim(Text value) {
        auto pos = value.find_first_not_of(" \t\r\n");
        return pos == value.npos ? Text{} : value.substr(pos, value.find_last_not_of(" \t\r\n") - pos + 1);
    }
    static bool cmake(Text file) {
        return file.ends_with(".cmake") || file == "CMakeLists.txt" || file.ends_with("/CMakeLists.txt");
    }
    void add(std::string key, const std::string& target) {
        auto [i, added] = index_.try_emplace(std::move(key), target);
        if (!added && i->second != target) i->second.clear();
    }
    std::optional<std::string> mapped(Text key) const {
        for (auto prefix = key; !prefix.empty();) {
            if (auto i = index_.find(prefix); i != index_.end())
                return i->second.empty() ? std::string{} : i->second + std::string(key.substr(prefix.size()));
            auto slash = prefix.rfind('/');
            if (slash == Text::npos) break;
            prefix = prefix.substr(0, slash);
        }
        return {};
    }

    std::optional<std::string> lookup(Text key) const {
        auto direct = mapped(key);
        auto start = key.find("${");
        bool numeric = start == Text::npos;
        if (numeric) start = std::min({key.find("%u"), key.find("%d"), key.find("%i")});
        if (start == Text::npos) return direct;
        auto end = numeric ? start + 1 : key.find('}', start + 2);
        if (end == Text::npos) return direct;
        auto prefix = key.substr(0, start), suffix = key.substr(end + 1);
        auto name = key.substr(key.rfind('/') + 1);
        std::optional<std::string> pattern = direct;
        unsigned count{};
        for (auto i = index_.lower_bound(prefix); i != index_.end() && i->first.starts_with(prefix); ++i) {
            const auto& [old, next] = *i;
            if (old.size() <= prefix.size() + suffix.size() || !old.ends_with(suffix)) continue;
            auto part = Text(old).substr(start, old.size() - start - suffix.size());
            if (part.contains('/') || (numeric && part.find_first_not_of("0123456789") != Text::npos)) continue;
            if (!pattern && old == next) pattern = std::string(key);
            if (!pattern) {
                auto file = Text(old).substr(old.rfind('/') + 1);
                if (!next.ends_with(file) || next.size() <= file.size() || next[next.size() - file.size() - 1] != '/')
                    return std::string{};
                pattern = next.substr(0, next.size() - file.size()) + std::string(name);
            }
            auto offset = pattern->find(key.substr(start, end + 1 - start));
            if (offset == Text::npos || std::string(*pattern).replace(offset, end + 1 - start, part) != next)
                return std::string{};
            ++count;
        }
        if (!direct && count == 1 && *pattern != key) return std::string{};
        return pattern;
    }

    enum class Base { Auto, Local, Font, Model, Project, Assets };
    struct Writer {
        const AssetRelinker& links;
        Text source, input;
        Path before, after;
        std::string result, error;
        std::size_t copied{};
        std::set<std::string, std::less<>> assetRoots{};

        void reject(Text reason, Text value) {
            if (error.empty()) error = std::string(source) + ": " + std::string(reason) + " " + std::string(value);
        }
        std::string resolve(Text value, Base base) {
            std::string replacement;
            bool found{};
            auto accept = [&](std::string next) {
                if (next.empty() || (found && replacement != next)) reject("Ambiguous asset reference", value);
                replacement = std::move(next);
                found = true;
            };
            auto rooted = [&](Text root, Text tail, Text prefix = {}) {
                auto key = std::string(root) + std::string(tail);
                auto target = links.lookup(key);
                if (!target) return;
                if (target->empty() && (value.contains("${") || value.contains('%')))
                    return reject("Cannot partially relocate asset pattern", value);
                if (!target->starts_with(root) || target->empty()) return reject("Invalid destination for", value);
                accept(std::string(prefix) + target->substr(root.size()));
            };
            auto local = [&] {
                auto old = (before / path(value)).lexically_normal();
                auto key = utf8(old);
                if (found && !links.index_.contains(key)) return;
                auto target = links.lookup(key);
                if (!target) return;
                if (target->empty()) return reject("Ambiguous asset reference", value);
                auto next = path(*target);
                if (next == old && before == after) return accept(std::string(value));
                auto relative = utf8(next.lexically_relative(after));
                if ((base == Base::Font && relative.contains('/')) ||
                    (base == Base::Model && relative.contains("..")))
                    return reject("File must remain beside its dependency", value);
                if (value.starts_with("./") && !relative.starts_with("../")) relative.insert(0, "./");
                accept(std::move(relative));
            };
            if (base == Base::Assets) rooted("assets/", value);
            else if (base == Base::Local || base == Base::Font || base == Base::Model ||
                value.starts_with("../") || value.starts_with("./")) local();
            else if (base == Base::Project || value.starts_with("assets/") || value.starts_with("src/"))
                rooted("", value);
            else if (value.starts_with("UI/")) rooted("src/ui/", value.substr(3), "UI/");
            else if (value.starts_with("Lua/")) rooted("src/scripts/lua/", value.substr(4), "Lua/");
            else if (value.ends_with(".origin.json") && !value.starts_with("origins/"))
                rooted("assets/origins/", value);
            else {
                rooted("assets/", value);
                if (value.ends_with(".lua")) rooted("src/scripts/lua/", value);
                if (!found || (before != "assets" && before != "src/scripts/lua")) local();
            }
            return replacement;
        }
        void rewrite(Text raw, Base base = Base::Auto, char quote = 0, bool json = false) {
            if (raw.empty() || raw.find_first_of("./\\") == Text::npos || !error.empty()) return;
            Text value = raw, prefix;
            std::string decoded;
            if (json && raw.contains('\\')) {
                auto token = Alpha::Json::Codec{}.parse(Text(raw.data() - 1, raw.size() + 2));
                if (!token || !token->getIf<std::string>()) return reject("Invalid path", raw);
                decoded = *token->getIf<std::string>();
                value = decoded;
            }
            if (cmake(source) && value.starts_with("${")) {
                auto pos = value.find("}/");
                if (pos == Text::npos) return;
                prefix = value.substr(0, pos + 2);
                value.remove_prefix(prefix.size());
                if (assetRoots.contains(prefix.substr(2, prefix.size() - 4))) base = Base::Assets;
                else if (prefix == "${CMAKE_CURRENT_LIST_DIR}/") base = Base::Local;
                else if (prefix == "${CMAKE_CURRENT_SOURCE_DIR}/")
                    base = source.ends_with(".cmake") && (before.empty() || source.starts_with("cmake/")) ?
                           Base::Project : Base::Local;
                else if (prefix == "${PROJECT_SOURCE_DIR}/" || prefix == "${CMAKE_SOURCE_DIR}/") base = Base::Project;
                else if (value.starts_with("assets/") || value.starts_with("src/")) base = Base::Project;
                else return;
            }
            if (value.empty() || value.starts_with('/') || value.contains(':') || value.contains('\0') ||
                value.find_first_of("\r\n\t") != Text::npos) return;
            bool windows = value.contains('\\') && !value.contains('/');
            if (windows) {
                decoded = value;
                std::ranges::replace(decoded, '\\', '/');
                value = decoded;
            }
            auto next = resolve(value, base);
            if (next.empty() || next == value || !error.empty()) return;
            if ((quote && next.contains(quote)) || (!quote && cmake(source) && next.find_first_of(" \t;()#") != Text::npos) ||
                (base == Base::Model && next.contains('#')) || next.contains('\\'))
                return reject("Cannot safely encode relocated path", raw);
            if (windows) {
                if (json || (base != Base::Model && base != Base::Font)) return reject("Escaped asset reference", raw);
                std::ranges::replace(next, '/', '\\');
            }
            auto offset = std::size_t(raw.data() - input.data());
            result.append(input.substr(copied, offset - copied)).append(prefix).append(next);
            copied = offset + raw.size();
        }
        void document(const Span& node, Text key = {}) {
            if (!node.key.empty()) key = node.key;
            const auto& r = node.range;
            if (input[r.begin] == '"') {
                if (key == "originOverrides") {
                    auto item = Alpha::Json::Codec{}.parse(input.substr(r.begin, r.end - r.begin));
                    if (!item || !item->getIf<std::string>()) return reject("Invalid Origin override", key);
                    const auto& value = *item->getIf<std::string>();
                    if (!value.contains(':')) return;
                    auto next = links.rewriteReference(source, value);
                    if (!next) error = next.error();
                    else if (*next != value) {
                        auto encoded = Alpha::Json::Codec{}.serialize(*next);
                        if (!encoded) return reject("Cannot encode Origin override", value);
                        result.append(input.substr(copied, r.begin - copied)).append(*encoded);
                        copied = r.end;
                    }
                } else if (!isLabel(key)) rewrite(input.substr(r.begin + 1, r.end - r.begin - 2), Base::Auto, '"', true);
                return;
            }
            for (const auto& child : node.children) {
                if (child.key == "value") {
                    auto name = node.field("name").range;
                    if (name.end > name.begin + 1 && isLabel(input.substr(name.begin + 1, name.end - name.begin - 2))) continue;
                }
                document(child, key);
            }
        }
        void model(Text line) {
            auto split = line.find_first_of(" \t");
            if (split == Text::npos) return;
            auto key = line.substr(0, split);
            auto tail = trim(line.substr(split));
            auto file = [&](Text token, Base base) {
                if (token.empty()) return;
                if (token.front() == '"') {
                    auto end = token.find('"', 1);
                    if (end == Text::npos) return reject("Unclosed filename", token);
                    rewrite(token.substr(1, end - 1), base, '"');
                } else rewrite(trim(token.substr(0, token.find('#'))), base);
            };
            if (source.ends_with(".fnt")) {
                if (key != "page") return;
                auto pos = tail.find("file=");
                if (pos != Text::npos) file(trim(tail.substr(pos + 5)), Base::Font);
                return;
            }
            if (source.ends_with(".obj") ? key != "mtllib" :
                (!key.starts_with("map_") && key != "bump" && key != "disp" && key != "decal" && key != "refl" && key != "norm"))
                return;
            auto pop = [&] {
                auto token = tail.substr(0, tail.find_first_of(" \t"));
                tail = trim(tail.substr(token.size()));
                return token;
            };
            while (tail.starts_with('-')) {
                auto option = pop();
                pop();
                if (option == "-mm") pop();
                if (option == "-o" || option == "-s" || option == "-t")
                    for (int i = 0; i < 2; ++i) {
                        auto token = tail.substr(0, tail.find_first_of(" \t"));
                        if (token.empty() || token.find_first_not_of("0123456789.-+") != Text::npos) break;
                        pop();
                    }
            }
            file(tail, Base::Model);
        }
        void code() {
            const bool lua = source.ends_with(".lua"), build = cmake(source), cpp = !lua && !build;
            auto word = [](Text head) {
                return head.substr(head.find_last_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ_0123456789") + 1);
            };
            auto literal = [&](std::size_t start, Text token, char quote) {
                auto line = input.substr(0, start);
                line = trim(line.substr(line.rfind('\n') + 1));
                if (line.ends_with('=') || line.ends_with('(') || line.ends_with('{'))
                    line = trim(line.substr(0, line.size() - 1));
                auto key = word(line);
                if (build && line.starts_with("set(") && !key.empty() && trim(line.substr(4)) == key) {
                    if (token == "${CMAKE_CURRENT_SOURCE_DIR}/assets" || token == "${PROJECT_SOURCE_DIR}/assets" ||
                        token == "${CMAKE_SOURCE_DIR}/assets" || token == "assets")
                        assetRoots.emplace(key);
                    else assetRoots.erase(key);
                }
                if (isLabel(key) || (build && line.starts_with("message("))) return;
                rewrite(token, cpp && (key == "embed" || key == "include") ? Base::Local : Base::Auto, quote);
            };
            std::size_t i{};
            auto block = [&](std::size_t start, Text end, bool comment) {
                auto stop = input.find(end, i);
                if (stop == Text::npos) {
                    reject("Unclosed literal or comment", end);
                    i = input.size();
                    return;
                }
                if (!comment) literal(start, input.substr(i, stop - i), '"');
                i = stop + end.size();
            };
            while (i < input.size() && error.empty()) {
                auto rest = input.substr(i);
                bool comment = (lua && rest.starts_with("--")) || (build && rest.starts_with('#')) ||
                               (cpp && rest.starts_with("//"));
                if (comment) i += build ? 1 : 2;
                if (!cpp && i < input.size() && input[i] == '[') {
                    auto end = input.find_first_not_of('=', i + 1);
                    if (end != Text::npos && input[end] == '[') {
                        auto start = i;
                        i = end + 1;
                        block(start, "]" + std::string(end - start - 1, '=') + "]", comment);
                        continue;
                    }
                }
                if (comment) {
                    i = input.find('\n', i);
                    continue;
                }
                if (cpp && rest.starts_with("/*")) {
                    i += 2;
                    block(i, "*/", true);
                    continue;
                }
                if (cpp && rest.starts_with("R\"")) {
                    auto open = rest.find('(');
                    if (open <= 18) {
                        auto start = i;
                        i += open + 1;
                        block(start, ")" + std::string(rest.substr(2, open - 2)) + "\"", false);
                        continue;
                    }
                }
                auto ch = input[i];
                if (cpp && ch == '\'' && i && input[i - 1] >= '0' && input[i - 1] <= '9') {
                    ++i;
                    continue;
                }
                if (ch == '"' || (!build && ch == '\'')) {
                    auto start = i++;
                    while (i < input.size() && input[i] != ch) {
                        if (input[i] == '\\') ++i;
                        ++i;
                    }
                    if (i >= input.size()) return reject("Unclosed string", input.substr(start, 48));
                    if (!cpp || ch == '"') literal(start, input.substr(start + 1, i - start - 1), ch);
                    ++i;
                } else if (build && Text("() \t\r\n").find(ch) == Text::npos) {
                    auto size = std::min(rest.size(), rest.find_first_of("() \t\r\n\"#"));
                    literal(i, rest.substr(0, size), 0);
                    i += size;
                } else ++i;
            }
        }
        Result finish() {
            if (!error.empty()) return Alpha::Engine::fail(std::move(error));
            result.append(input.substr(copied));
            return std::move(result);
        }
    };
    Writer writer(Text source, Text text) const {
        auto moved = lookup(source);
        Writer out{*this, source, text, path(source).parent_path(), path(moved ? Text(*moved) : source).parent_path(), {}, {}};
        if (moved && moved->empty()) out.reject("Ambiguous relocation of", source);
        return out;
    }

  public:
    using Moves = std::vector<std::pair<std::string, std::string>>;
    static bool isLabel(Text key) {
        for (Text word : {"text", "label", "name", "title", "caption", "description", "tooltip", "hint",
                          "comment", "message", "id", "theme", "palette", "placeholder", "print", "printf"})
            if (key == word) return true;
        return false;
    }
    explicit AssetRelinker(const Moves& moves) {
        for (const auto& [from, to] : moves) {
            add(from, to);
            if (!from.starts_with("assets/shaders/")) continue;
            for (Text extension : {".slang", ".shade", ".ashader"}) {
                if (!from.ends_with(extension)) continue;
                auto key = from.substr(0, from.size() - extension.size());
                auto next = to.substr(0, to.rfind('.'));
                for (Text alias : {"", ".slang", ".shade", ".ashader"})
                    if (alias != extension) add(key + std::string(alias), next + std::string(alias));
            }
        }
    }
    static bool supported(Text source) {
        if (source == "asset-guids.json") return false;
        if (cmake(source)) return true;
        for (Text ext : {".json", ".mat", ".lua", ".fnt", ".obj", ".mtl", ".cpp", ".hpp", ".h", ".c", ".cc",
                         ".cxx", ".inl", ".slang", ".slangh", ".shade", ".glsl", ".frag", ".vert"})
            if (source.ends_with(ext)) return true;
        return false;
    }
    Result rewriteReference(Text source, Text value) const {
        auto out = writer(source, value);
        if (value.starts_with("removed:") || value.starts_with("material:") || value.starts_with("field:")) {
            bool field = value.starts_with("field:");
            value.remove_prefix(value.find(':') + 1);
            auto end = value.find(':');
            if (field != (end != Text::npos) || (!value.starts_with("UI/") && !value.starts_with("Lua/")))
                return out.finish();
            value = value.substr(0, end);
        }
        out.rewrite(value);
        return out.finish();
    }
    Alpha::Engine::Result<std::optional<std::string>> rewriteChanged(Text source, Text text) const {
        if (!supported(source) || (source.ends_with(".obj") && !text.contains("mtllib"))) return {};
        auto out = writer(source, text);
        if (text.starts_with("\xef\xbb\xbf")) {
            text.remove_prefix(3);
            out.input = text;
            out.result.append("\xef\xbb\xbf");
        }
        if (source.ends_with(".json") || source.ends_with(".mat")) {
            Alpha::Json::Value doc;
            auto root = Alpha::Engine::Authoring::JsonSource::parse(text, doc);
            if (!root) return Alpha::Engine::fail(std::string(source) + ": Cannot safely relink invalid JSON");
            out.document(*root);
        } else if (source.ends_with(".fnt") || source.ends_with(".obj") || source.ends_with(".mtl")) {
            while (!text.empty()) {
                auto end = text.find('\n');
                out.model(trim(text.substr(0, end)));
                if (end == Text::npos) break;
                text.remove_prefix(end + 1);
            }
        } else out.code();
        if (!out.copied && out.error.empty()) return {};
        return out.finish();
    }
    Result rewrite(Text source, Text text) const {
        auto changed = rewriteChanged(source, text);
        if (!changed) return Alpha::Engine::fail(std::move(changed.error()));
        return *changed ? std::move(**changed) : std::string(text);
    }
};
}
