#include "LspProtocol.hpp"
#include "LspSemantic.hpp"
#include "../core/Utf8.hpp"
#include <charconv>
#include <limits>
#include <set>

namespace Editor::Lsp {
std::string uri(const std::filesystem::path& file) {
    std::string result = "file://";
#ifdef _WIN32
    result += '/';
#endif
    constexpr auto digits = "0123456789ABCDEF";
    for (unsigned char c : file.generic_u8string()) {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
            std::string_view("/:-._~").contains(c))
            result += char(c);
        else {
            result += '%';
            result += digits[c >> 4];
            result += digits[c & 15];
        }
    }
    return result;
}

std::filesystem::path path(std::string_view name) {
    if (!name.starts_with("file:///")) return {};
    name.remove_prefix(7);
    std::u8string plain;
    for (std::size_t i = 0; i < name.size(); ++i) {
        auto c = static_cast<unsigned char>(name[i]);
        if (c == '%') {
            if (i + 2 >= name.size()) return {};
            auto first = name.data() + i + 1;
            auto [end, ec] = std::from_chars(first, first + 2, c, 16);
            if (ec != std::errc{} || end != first + 2 || c == '/' || c == '\\') return {};
            i += 2;
        }
        if (c < 32) return {};
        plain += char8_t(c);
    }
    if (plain.starts_with(u8"//")) return {};
    std::string_view remaining(reinterpret_cast<const char*>(plain.data()), plain.size());
    char32_t point;
    while (!remaining.empty())
        if (!Utf8::next(remaining, point)) return {};
#ifdef _WIN32
    if (plain.size() < 4 || plain[2] != ':' || plain[3] != '/' || plain.find(':', 3) != plain.npos) return {};
    plain.erase(0, 1);
#endif
    std::filesystem::path file(plain);
    return file.is_absolute() ? file.lexically_normal() : std::filesystem::path{};
}

const Value& field(const Value& v, std::string_view key) {
    static const Value empty;
    auto p = v.find(key);
    return p ? *p : empty;
}
const Array& list(const Value& v) {
    static const Array empty;
    auto p = v.getIf<Array>();
    return p ? *p : empty;
}
std::string_view str(const Value& v) {
    auto s = v.getIf<std::string>();
    return s ? std::string_view(*s) : std::string_view{};
}
int number(const Value& v, int fallback) {
    auto n = v.getIf<std::int64_t>();
    return n && *n >= 0 && *n <= std::numeric_limits<int>::max() ? int(*n) : fallback;
}
Object position(LspPosition p) {
    return {{"line", p.line}, {"character", p.character}};
}

static bool split(std::string_view text, std::size_t at) {
    return at && at < text.size() &&
           ((text[at] & 0xc0) == 0x80 || (text[at - 1] == '\r' && text[at] == '\n'));
}
Object change(std::string_view previous, std::string_view current) {
    constexpr std::size_t block = 64;
    auto shared = std::min(previous.size(), current.size());
    std::size_t start{};
    while (shared - start >= block && previous.substr(start, block) == current.substr(start, block))
        start += block;
    while (start < shared && previous[start] == current[start]) ++start;
    while (split(previous, start) || split(current, start)) --start;
    auto end = previous.size(), next = current.size();
    while (std::min(end, next) - start >= block &&
           previous.substr(end - block, block) == current.substr(next - block, block)) {
        end -= block;
        next -= block;
    }
    while (end > start && next > start && previous[end - 1] == current[next - 1]) {
        --end;
        --next;
    }
    while (split(previous, end) || split(current, next)) {
        ++end;
        ++next;
    }
    auto first = lspPosition(previous, start);
    auto last = lspPosition(previous.substr(start), end - start);
    if (!last.line) last.character += first.character;
    last.line += first.line;
    return {{"range", Object{{"start", position(first)}, {"end", position(last)}}},
            {"text", current.substr(start, next - start)}};
}
static std::optional<LspRange> range(const Value& v) {
    auto read = [](const Value& point) {
        return LspPosition{unsigned(number(field(point, "line"))), unsigned(number(field(point, "character")))};
    };
    LspRange r{read(field(v, "start")), read(field(v, "end"))};
    if (r.start > r.end || std::max({r.start.line, r.start.character, r.end.line, r.end.character}) == ~0u) return {};
    return r;
}

Object initialize(const std::filesystem::path& root) {
    const Array formats{"plaintext", "markdown"};
    Array kinds;
    for (int i = 1; i <= int(CodeKind::TypeParameter); ++i) kinds.emplace_back(i);
    Object completion{{"completionItem", Object{{"snippetSupport", false}, {"documentationFormat", formats},
                                                 {"labelDetailsSupport", true}}},
                      {"completionItemKind", Object{{"valueSet", std::move(kinds)}}}};
    Object text{{"hover", Object{{"contentFormat", formats}}},
                {"semanticTokens", SemanticLegend::capabilities()},
                {"codeAction", Object{{"codeActionLiteralSupport", Object{{"codeActionKind", Object{
                    {"valueSet", Array{"quickfix"}}}}}}, {"isPreferredSupport", true}}},
                {"formatting", Object{}},
                {"inlayHint", Object{}},
                {"definition", Object{{"linkSupport", true}}},
                {"completion", std::move(completion)},
                {"signatureHelp", Object{{"signatureInformation", Object{{"documentationFormat", formats}}}}},
                {"publishDiagnostics", Object{{"versionSupport", true}}}};
    Object caps{{"general", Object{{"positionEncodings", Array{"utf-16"}}}},
                {"workspace", Object{{"configuration", true},
                                     {"semanticTokens", Object{{"refreshSupport", true}}},
                                     {"inlayHint", Object{{"refreshSupport", true}}},
                                     {"workspaceFolders", true},
                                     {"workspaceEdit", Object{{"documentChanges", true}}}}},
                {"textDocument", std::move(text)}};
    return {{"processId", nullptr},
            {"rootUri", uri(root)},
            {"capabilities", std::move(caps)},
            {"workspaceFolders", Array{Object{{"uri", uri(root)}, {"name", "AlphaEditor"}}}}};
}
Value configuration(const Value& items, const Object& settings) {
    Array values;
    for (const auto& item : list(items)) {
        auto section = str(field(item, "section"));
        if (section.empty())
            values.emplace_back(settings);
        else if (auto it = settings.find(section); it != settings.end())
            values.push_back(it->second);
        else
            values.emplace_back(nullptr);
    }
    return values;
}

static std::string markup(const Value& v) {
    auto text = str(v);
    if (text.empty()) text = str(field(v, "value"));
    std::string result(text.substr(0, 2052));
    for (const auto& part : list(v)) {
        if (result.size() >= 2048) break;
        if (!result.empty()) result += '\n';
        result += markup(part);
    }
    std::erase(result, '\r');
    if (result.size() > 2048) {
        std::size_t end = 2048;
        while (end && (result[end] & 0xc0) == 0x80) --end;
        result.resize(end);
    }
    return result;
}
std::string help(const Value& result, bool signature) {
    if (!signature) return markup(field(result, "contents"));
    const auto& items = list(field(result, "signatures"));
    if (items.empty()) return {};
    auto& sig = items[std::min<std::size_t>(number(field(result, "activeSignature"), 0), items.size() - 1)];
    return markup(field(sig, "label")) + "\n" + markup(field(sig, "documentation"));
}
static void addLocation(std::vector<LspLocation>& out, const Value& item) {
    bool link = item.find("targetUri");
    auto at = range(field(item, link ? "targetSelectionRange" : "range"));
    if (!at) return;
    auto file = path(str(field(item, link ? "targetUri" : "uri")));
    if (!file.empty()) out.push_back({std::move(file), *at});
}
std::vector<LspLocation> locations(const Value& result) {
    std::vector<LspLocation> out;
    out.reserve(std::min(list(result).size(), std::size_t{16384}));
    if (result.getIf<Object>()) addLocation(out, result);
    for (auto& item : list(result)) addLocation(out, item);
    return out;
}
std::optional<std::vector<LspLocation>> locationBatches(std::string_view packet, int id) {
    constexpr std::size_t batch = 64 * 1024;
    if (id <= 1 || packet.size() < batch) return {};
    auto first = packet.find('['), last = packet.rfind(']');
    if (first >= 1024 || last == packet.npos || last <= first || packet.size() - last > 1024) return {};
    std::string envelope(packet.substr(0, first + 1));
    envelope += packet.substr(last);
    auto header = Codec{}.parse(envelope);
    if (!header || number(field(*header, "id")) != id || header->find("method") || header->find("error") ||
        !field(*header, "result").getIf<Array>())
        return {};

    std::vector<LspLocation> out;
    out.reserve(std::min((last - first) / 100, std::size_t{16384}));
    std::string part;
    unsigned depth{};
    bool quoted{};
    for (auto i = first + 1; i <= last; ++i) {
        auto c = packet[i];
        if (quoted) {
            if (c == '\\') ++i;
            else if (c == '"') quoted = false;
        } else if (c == '"') quoted = true;
        else if (c == '[' || c == '{') {
            if (++depth + 2 > maxDepth) return {};
        }
        else if ((c == ',' && !depth && i - first >= batch) || i == last) {
            part.assign(1, '[');
            part.append(packet.substr(first + 1, i - first - 1));
            part += ']';
            auto items = Codec{}.parse(part);
            if (!items || list(*items).empty()) return {};
            for (const auto& item : list(*items)) addLocation(out, item);
            first = i;
        } else if (c == ']' || c == '}') {
            if (!depth) return {};
            --depth;
        }
    }
    if (first != last || depth || quoted) return {};
    return out;
}
std::vector<LspIssue> issues(const Value& result) {
    std::vector<LspIssue> out;
    std::size_t budget = 128 * 1024;
    for (const auto& item : list(result)) {
        auto at = range(field(item, "range"));
        if (!at) continue;
        out.push_back({*at, markup(field(item, "message")), number(field(item, "severity"), 1) > 1});
        if (budget && (item.find("code") || item.find("data") || item.find("source"))) {
            if (auto data = Codec{}.serialize(item); data && data->size() <= std::min<std::size_t>(budget, 16384)) {
                budget -= data->size();
                out.back().diagnostic = std::move(*data);
            }
        }
        if (out.size() == 256) break;
    }
    return out;
}
Object fixContext(LspPosition at, std::span<const LspIssue> issues) {
    Array diagnostics;
    auto point = position(at);
    Object bounds{{"start", point}, {"end", point}};
    bool exact{};
    for (const auto& issue : issues) {
        const auto range = issue.range;
        if (range.start.line > at.line || range.end.line < at.line) continue;
        const bool contains = range.start <= at && range.end >= at;
        if (!contains && exact) continue;
        if (contains && !exact) {
            diagnostics.clear();
            exact = true;
        }
        if (diagnostics.size() == 16) continue;
        Object span{{"start", position(range.start)}, {"end", position(range.end)}};
        if (diagnostics.empty()) bounds = span;
        if (!issue.diagnostic.empty()) {
            if (auto original = Codec{}.parse(issue.diagnostic)) {
                diagnostics.push_back(std::move(*original));
                continue;
            }
        }
        diagnostics.emplace_back(Object{{"range", std::move(span)}, {"message", issue.message},
                                        {"severity", issue.warning ? 2 : 1}});
    }
    return {{"range", std::move(bounds)}, {"context", Object{{"diagnostics", std::move(diagnostics)},
                                                             {"only", Array{"quickfix"}}, {"triggerKind", 1}}}};
}
static bool appendEdits(std::vector<LspEdit>& out, const Value& set, const std::filesystem::path& file,
                        std::size_t limit) {
    if (!set.getIf<Array>()) return false;
    for (auto& change : list(set)) {
        auto at = range(field(change, "range"));
        auto text = field(change, "newText").getIf<std::string>();
        if (!at || !text || out.size() >= limit || change.find("annotationId") || text->contains('\0'))
            return false;
        out.push_back({file, *at, *text});
    }
    return true;
}
std::vector<LspEdit> formatting(const Value& result) {
    std::vector<LspEdit> out;
    if (!appendEdits(out, result, {}, 16384)) return {};
    return out;
}
std::vector<CodeSuggestion> completions(const Value& result, std::string_view prefix) {
    std::vector<CodeSuggestion> out;
    std::set<std::string_view> seen;
    for (const auto& item : list(result.find("items") ? field(result, "items") : result)) {
        if (number(field(item, "insertTextFormat")) == 2) continue;
        const auto& edit = field(item, "textEdit");
        auto text = str(field(edit, "newText"));
        if (text.empty()) text = str(field(item, "insertText"));
        if (text.empty()) text = str(field(item, "label"));
        while (text.starts_with(' ')) text.remove_prefix(1);
        if (text.empty() || text.size() > 256 || text.find_first_of("\r\n") != text.npos) continue;
        if (!text.starts_with(prefix) || text == prefix) continue;
        auto bounds = range(field(edit, edit.find("replace") ? "replace" : "range"));
        if ((item.find("textEdit") && !bounds) || seen.contains(text)) continue;
        std::vector<LspEdit> imports;
        if (auto extra = item.find("additionalTextEdits")) {
            if (!appendEdits(imports, *extra, {}, 32) ||
                std::ranges::any_of(imports, [](const auto& edit) { return edit.text.size() > 4096; })) continue;
        }
        seen.insert(text);
        auto detail = markup(field(item, "detail"));
        if (detail.empty()) {
            const auto& labels = field(item, "labelDetails");
            detail = markup(field(labels, "detail"));
            auto description = markup(field(labels, "description"));
            if (!description.empty() && !detail.empty()) detail += "  ";
            detail += description;
        }
        auto doc = markup(field(item, "documentation"));
        if (!doc.empty()) detail += "\n" + doc;
        if (!imports.empty()) detail = "Auto import: " + imports.front().text + "\n" + detail;
        out.push_back({std::string(text), std::move(detail), bounds, std::move(imports),
                       completionKind(number(field(item, "kind"), 0))});
        if (out.size() == 192) break;
    }
    return out;
}

// A workspace edit is one transaction. Refuse the entire response on stale versions,
// unsupported resource operations, or invalid ranges.
std::vector<LspEdit> edits(const Value& result, const Versions& versions) {
    std::vector<LspEdit> out;
    auto append = [&](std::string_view name, const Value& set, const Value* version) {
        auto file = path(name);
        if (file.empty() || !set.getIf<Array>()) return false;
        if (version && !version->getIf<std::nullptr_t>()) {
            auto it = versions.find(file);
            if (it == versions.end() || number(*version) != int(it->second)) return false;
        }
        return appendEdits(out, set, file, 16384);
    };
    if (auto changes = field(result, "changes").getIf<Object>()) {
        if (result.find("documentChanges")) return {};
        for (auto& [name, set] : *changes)
            if (!append(name, set, nullptr)) return {};
    } else
        for (auto& group : list(field(result, "documentChanges"))) {
            const auto& doc = field(group, "textDocument");
            if (group.find("kind") || !append(str(field(doc, "uri")), field(group, "edits"), doc.find("version")))
                return {};
        }
    return out;
}
std::vector<CodeFix> fixes(const Value& result, const Versions& versions) {
    std::vector<CodeFix> out;
    std::size_t total{};
    for (const auto& item : list(result)) {
        auto title = str(field(item, "title"));
        auto kind = str(field(item, "kind"));
        if (item.find("disabled") || title.empty() || title.size() > 512 ||
            (!kind.empty() && kind != "quickfix" && !kind.starts_with("quickfix."))) continue;
        auto changes = edits(field(item, "edit"), versions);
        if (changes.empty()) continue;
        if ((total += changes.size()) > 16384) break;
        out.push_back({std::string(title), std::move(changes), field(item, "isPreferred") == Value(true)});
        if (out.size() == 32) break;
    }
    std::stable_partition(out.begin(), out.end(), [](const auto& fix) { return fix.preferred; });
    return out;
}
std::vector<TypeHint> typeHints(const Value& result) {
    std::vector<TypeHint> out;
    for (const auto& item : list(result)) {
        const auto& pos = field(item, "position");
        auto line = number(field(pos, "line")), column = number(field(pos, "character"));
        const auto kind = number(field(item, "kind"), 0);
        if (line < 0 || column < 0 || (kind && kind != 1)) continue;
        const auto& label = field(item, "label");
        std::string text(str(label).substr(0, 257));
        for (const auto& part : list(label)) {
            text += str(field(part, "value")).substr(0, 257);
            if (text.size() > 256) break;
        }
        if (text.empty() || text.size() > 256 || text.find_first_of("\r\n\t") != text.npos ||
            (!kind && !text.starts_with(':') && !text.starts_with("->"))) continue;
        out.push_back({{unsigned(line), unsigned(column)}, std::move(text)});
        if (out.size() == 4096) break;
    }
    std::ranges::sort(out, {}, &TypeHint::at);
    return out;
}
}
