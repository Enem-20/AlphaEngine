#pragma once
#include "EditorProject.hpp"

#include <Alpha/Engine/SaveFile.hpp>
#include <Alpha/Engine/GameUI.hpp>
#include <algorithm>
#include <cctype>
#include <set>
#include <sstream>
#include "UndoTree.hpp"
#include "TextChange.hpp"
#include "CodeLanguages.hpp"
#include "CodeBlocks.hpp"
#include "CodeLines.hpp"
#include "IncludeDirective.hpp"
#include "LspTypes.hpp"
#include "LspChange.hpp"
#include "WidgetCompletion.hpp"
#include "SchemaCatalog.hpp"

namespace Editor {
using namespace Alpha::Engine;

class CodeDocument {
    UndoTree<TextChange, 256, 8 * 1024 * 1024> history_;
    std::string original_;
    mutable unsigned compared_{};
    mutable bool changed_{};
    CodeWords words_, keywords_;
    CodeHints hints_;
    mutable CodeBlocks blocks_;
    std::string owner_;
    std::size_t prefix_{};
    std::vector<CodeSuggestion> semantic_;
    CodeKind contextKind_{};
    mutable CodeLines index_;
    CodeLines& lines() const { return index_.ensure(text); }
    bool crlf_{}, bom_{}, lua_{}, json_{}, schemaChoices_{};
    static bool continuation(char c) { return (static_cast<unsigned char>(c) & 192) == 128; }
    void dictionary() {
        EditorLanguages::load({path, words_, hints_}, keywords_, lua_, json_);
        if (json_) return;
        if (lua_) hints_.indexLua(text, blocks_, history_.head());
        for (std::size_t i = 0; i < text.size();) {
            if (lua_ && blocks_.color(text, true, history_.head(), i, text.size())) continue;
            if (!word(text[i])) {
                ++i;
                continue;
            }
            auto from = i++;
            while (i < text.size() && word(text[i])) ++i;
            if (i - from > 1 && !std::isdigit(static_cast<unsigned char>(text[from]))) {
                auto entry = words_.try_emplace(text.substr(from, i - from), CodeKind::Unknown).first;
                if (entry->second == CodeKind::Unknown) entry->second = localKind(text, from, i, lua_);
            }
        }
    }
    std::string memberOwner(std::size_t at) const {
        auto before = std::string_view(text).substr(0, at);
        const bool pointer = !lua_ && before.ends_with("->");
        if (pointer) before.remove_suffix(2);
        else if (before.ends_with('.') || (lua_ && before.ends_with(':'))) before.remove_suffix(1);
        else return {};
        auto first = before.size();
        while (first && word(before[first - 1])) --first;
        if (lua_) {
            while (first >= 2 && before[first - 1] == '.' && word(before[first - 2])) {
                --first;
                while (first && word(before[first - 1])) --first;
            }
        }
        auto key = std::string(before.substr(first)) + (text[at - 1] == ':' ? ':' : '.');
        return std::string(hints_.owner(key, before.substr(0, first), history_.head(), pointer, blocks_, text));
    }
    void replay(const TextChange& change, bool forward, unsigned revision) {
        change.replay(text, forward, [&](auto pos, auto length, std::string_view value) {
            applyEdit(pos, length, value, revision);
        });
    }
    void applyEdit(std::size_t pos, std::size_t length, std::string_view value, unsigned revision) {
        auto affected = [&](std::size_t size) {
            auto first = begin(pos);
            return std::string_view(text).substr(first, end(pos + size) - first);
        };
        auto affectsDeclarations = [](std::string_view lines) {
            return lines.contains("function") || lines.contains("--") ||
                   lines.find_first_of("[]\\") != lines.npos;
        };
        const bool declarations = lua_ && affectsDeclarations(affected(length));
        index_.replace(text, pos, length, value);
        blocks_.invalidate(text, pos, revision, lua_);
        if (declarations || (lua_ && affectsDeclarations(affected(value.size()))))
            hints_.indexLua(text, blocks_, revision);
        move(pos + value.size());
    }

  public:
    std::filesystem::path path;
    const ProjectFiles* provider{};
    const ProjectFiles& storage() const { return provider ? *provider : Editor::project.files(); }
    bool readOnly{};
    bool editable() const { return !readOnly && (path.empty() || storage().editable(path)); }
    std::string readOnlyReason() const {
        if (!readOnly) {
            auto status = storage().access(path);
            if (!status.message.empty()) return status.message;
        }
        return "Read-only file";
    }
    std::string text;
    std::size_t cursor{}, anchor{};
    std::vector<std::string> choices;
    int choice{};
    static bool word(char c) { return c == '_' || std::isalnum(static_cast<unsigned char>(c)); }
    static std::string normalize(std::string s) {
        std::erase(s, '\r');
        return s;
    }
    const CodeDocument* draft(const std::filesystem::path& file) const {
        return file == path && dirty() ? this : nullptr;
    }
    bool dirty() const {
        if (text.size() != original_.size()) return true;
        // Undo branches and manual reversions may have the same content as the saved file.
        if (compared_ != history_.head()) {
            changed_ = text != original_;
            compared_ = history_.head();
        }
        return changed_;
    }
    std::size_t next(std::size_t i) const {
        if (i >= text.size()) return text.size();
        while (++i < text.size() && continuation(text[i])) {
        }
        return i;
    }
    std::size_t prev(std::size_t i) const {
        if (!i) return 0;
        while (--i && continuation(text[i])) {
        }
        return i;
    }
    std::size_t begin(std::size_t i) const { return i ? text.rfind('\n', i - 1) + 1 : 0; }
    std::size_t end(std::size_t i) const { return std::min(text.size(), text.find('\n', i)); }
    std::optional<IncludeDirective> includeAt(std::size_t at) const {
        if (lua_ || json_ || at >= text.size()) return {};
        auto first = begin(at);
        if (first >= 2) {
            const auto previous = text.find_last_not_of(" \t\r\v\f", first - 2);
            if (previous != text.npos && text[previous] == '\\') return {};
        }
        const auto stop = end(at);
        if (blocks_.color(text, false, history_.head(), first, stop) == Palette::codeString) return {};
        auto include = IncludeDirective::parse(std::string_view(text).substr(first, stop - first));
        if (!include) return {};
        include->begin += first;
        include->end += first;
        if (at < include->begin || at >= include->end) return {};
        return include;
    }
    int column(std::size_t at) const { return lines().column(text, std::min(at, text.size())); }
    std::size_t atColumn(std::size_t start, int col) const {
        return lines().atColumn(text, std::min(start, text.size()), col);
    }
    int maxColumns() const { return lines().widest(); }
    int lineCount() const { return lines().size(); }
    int row(std::size_t at) const { return lines().row(at); }
    std::size_t lineStart(int n) const { return lines().start(n); }
    std::size_t lineEnd(int n) const { return lines().end(n); }
    const auto& lastEdit() const { return lines().edit(); }
    std::size_t wordEdge(bool right) const {
        auto at = cursor;
        auto kind = [&](std::size_t i) {
            unsigned char c = text[i];
            return std::isspace(c) ? 0 : word(c) || c >= 128 ? 1 : 2;
        };
        if (right) {
            if (at == text.size()) return at;
            int group = kind(at);
            while (at < text.size() && kind(at) == group) at = next(at);
            while (at < text.size() && !kind(at)) at = next(at);
        } else {
            while (at && !kind(prev(at))) at = prev(at);
            if (!at) return at;
            int group = kind(prev(at));
            while (at && kind(prev(at)) == group) at = prev(at);
        }
        return at;
    }
    void selectWord(std::size_t at) {
        auto isWord = [&](std::size_t i) {
            unsigned char c = text[i];
            return word(static_cast<char>(c)) || c >= 128;
        };
        if (at >= text.size() || !isWord(at)) {
            move(at);
            return;
        }
        auto start = at, stop = next(at);
        while (start && isWord(prev(start))) start = prev(start);
        while (stop < text.size() && isWord(stop)) stop = next(stop);
        move(start);
        move(stop, true);
    }
    void selectLine(std::size_t at) {
        auto start = begin(at), stop = end(at);
        if (stop < text.size()) ++stop;
        move(start);
        move(stop, true);
    }
    void vertical(int dir, bool extend) {
        move(atColumn(lineStart(row(cursor) + dir), column(cursor)), extend);
    }
    void indent(bool remove) {
        if (!editable()) return;
        if (!remove && cursor == anchor) {
            replace(std::string(4 - column(cursor) % 4, ' '));
            return;
        }
        auto first = begin(std::min(cursor, anchor)), last = std::max(cursor, anchor);
        if (last > first && last != std::min(cursor, anchor) && text[last - 1] == '\n') --last;
        last = end(last);
        const bool backwards = cursor < anchor, single = cursor == anchor;
        const auto offset = cursor - first;
        std::string result;
        std::size_t skipped{};
        for (auto pos = first;;) {
            auto stop = end(pos);
            if (remove) {
                auto start = pos;
                if (pos < stop && text[pos] == '\t') ++pos;
                else
                    while (pos < stop && pos - start < 4 && text[pos] == ' ') ++pos;
                skipped = pos - start;
            } else result += "    ";
            result.append(text, pos, stop - pos);
            if (stop == last) break;
            result += '\n';
            pos = stop + 1;
        }
        move(first);
        move(last, true);
        replace(std::move(result));
        if (single) move(first + offset - std::min(offset, skipped));
        else {
            anchor = first;
            if (backwards) std::swap(anchor, cursor);
        }
    }
    void newline() {
        if (!editable()) return;
        const auto from = std::min(cursor, anchor), to = std::max(cursor, anchor);
        auto start = begin(from), i = start;
        while (i < from && (text[i] == ' ' || text[i] == '\t')) ++i;
        auto pad = text.substr(start, i - start);
        auto previous = std::string_view(text).substr(i, from - i);
        auto open = previous.empty() ? ' ' : previous.back();
        bool pair =
            to < text.size() && ((open == '{' && text[to] == '}') || (open == '(' && text[to] == ')') ||
                                 (open == '[' && text[to] == ']'));
        bool deepen =
            open == '{' || open == '(' || open == '[' ||
            (lua_ && (previous.ends_with(" then") || previous.ends_with(" do") || previous == "else" ||
                      previous == "repeat" || (previous.contains("function") && open == ')')));
        std::string value = "\n" + pad;
        if (deepen) value += pad.starts_with('\t') ? "\t" : "    ";
        auto target = from + value.size();
        if (pair) value += "\n" + pad;
        replace(std::move(value));
        move(target);
    }
    void move(std::size_t at, bool extend = false) {
        at = std::min(at, text.size());
        while (at && at < text.size() && continuation(text[at])) --at;
        cursor = at;
        if (!extend) anchor = at;
        choices.clear();
        semantic_.clear();
    }
    std::string selection() const {
        return text.substr(std::min(anchor, cursor), std::max(anchor, cursor) - std::min(anchor, cursor));
    }
    void replace(std::string value) {
        if (!editable()) return;
        if (value.empty() && cursor == anchor) return;
        auto pos = std::min(cursor, anchor);
        auto before = selection();
        if (value == before) {
            move(pos + value.size());
            return;
        }
        const auto& sample = value.empty() ? before : value;
        auto end = std::min<std::size_t>(24, sample.size());
        while (end < sample.size() && end && continuation(sample[end])) --end;
        auto fragment = sample.substr(0, end);
        for (char& c : fragment)
            if (c == '\n' || c == '\t') c = ' ';
        if (sample.size() > end) fragment += "...";
        std::string label = before.empty() ? "Insert " : value.empty() ? "Delete " : "Replace with ";
        label += sample == "\n" ? "newline" : "'" + fragment + "'";
        commit(TextChange{pos, std::move(before), std::move(value)}, std::move(label));
    }
    void commit(TextChange change, std::string label) {
        if (!editable() || change.empty()) return;
        auto& stored = history_.append(std::move(label), std::move(change));
        replay(stored, true, history_.head());
    }
    const auto& history() const { return history_; }
    void checkout(unsigned id) {
        if (!editable()) return;
        history_.visit(id, [&](const TextChange& change, bool forward) { replay(change, forward, id); });
    }
    void undo(bool redo = false) { checkout(history_.target(redo)); }
    unsigned lexicalColor(std::size_t at) const {
        return at < text.size() ? blocks_.color(text, lua_, history_.head(), at, at + 1, json_) : 0;
    }
    bool isJson() const { return json_; }
    void suggest(bool force = false) {
        choices.clear();
        semantic_.clear();
        if (!editable()) return;
        schemaChoices_ = false;
        contextKind_ = CodeKind::Unknown;
        choice = 0;
        prefix_ = cursor;
        while (prefix_ && word(text[prefix_ - 1])) --prefix_;
        auto prefix = text.substr(prefix_, cursor - prefix_);
        if (force) dictionary();
        owner_.clear();
        auto source = std::string_view(text);
        const unsigned color = cursor && !json_ ? lexicalColor(cursor - 1) : 0;
        if (color == Palette::codeComment) return;
        if (color == Palette::codeString &&
            (!prefix_ || !std::string_view("\"'#/.").contains(text[prefix_ - 1]))) return;
        if (json_ && SchemaCatalog::shared().complete(path, source.substr(0, prefix_), prefix, choices,
                                                       source.substr(cursor), &contextKind_)) {
            schemaChoices_ = true;
            return;
        }
        if (WidgetCompletion::suggest(source.substr(0, prefix_), prefix, lua_, json_, owner_, choices,
                                      WidgetSymbols::shared(), &contextKind_)) return;
        contextKind_ = CodeKind::Unknown;
        if (color == Palette::codeString) return;
        if (!json_) owner_ = memberOwner(prefix_);
        if (owner_.empty()) owner_ = hints_.scope(source.substr(0, prefix_));
        if (hints_.complete(owner_, prefix, choices)) {
            if (!owner_.ends_with("::")) contextKind_ = CodeKind::Method;
            return;
        }
        if (!force && prefix.size() < 2) return;
        // A global dictionary is not a list of members of an unresolved receiver.
        if (owner_.ends_with('.') || (owner_.ends_with(':') && !owner_.ends_with("::"))) return;
        for (auto it = words_.lower_bound(prefix); it != words_.end() && it->first.starts_with(prefix); ++it)
            if (it->first != prefix && (owner_.empty() || !keywords_.contains(it->first))) choices.push_back(it->first);
    }
    std::string_view signature(std::size_t start, std::size_t end) const {
        auto source = std::string_view(text);
        auto key = source.substr(start, end - start);
        auto name = end;
        while (name > start && word(text[name - 1])) --name;
        auto before = source.substr(0, name);
        if (!before.ends_with('.') && !(lua_ && before.ends_with(':')) && !before.ends_with("->"))
            return hints_.signature(key);
        auto owner = memberOwner(name);
        if (owner.empty()) return {};
        return hints_.signature(owner + std::string(source.substr(name, end - name)));
    }
    void suggestions(std::vector<CodeSuggestion> items) {
        // Keep SDK-specific completions that the general language server cannot infer.
        if (!editable() || items.empty() || choice != 0 || cursor < prefix_ || anchor != cursor) return;
        std::set<std::string_view> seen;
        std::vector<std::string> merged;
        for (const auto& item : items) {
            merged.push_back(item.text);
            seen.insert(lua_ ? std::string_view(item.text).substr(0, item.text.find('(')) : item.text);
        }
        for (auto& item : choices)
            if (!seen.contains(item)) merged.push_back(std::move(item));
        choices = std::move(merged);
        semantic_ = std::move(items);
    }
    CodeKind choiceKind(std::size_t i) const {
        if (i >= choices.size()) return CodeKind::Unknown;
        const bool fromServer = i < semantic_.size();
        if (fromServer && semantic_[i].kind != CodeKind::Unknown) return semantic_[i].kind;
        auto name = std::string_view(choices[i]);
        const bool call = name.contains('(');
        const auto key = name.substr(0, name.find('('));
        if (contextKind_ != CodeKind::Unknown) return contextKind_;
        if (auto known = words_.find(key); known != words_.end() && known->second != CodeKind::Unknown)
            return known->second;
        if (json_) return CodeKind::Property;
        if (call || (fromServer && semantic_[i].detail.starts_with("function "))) return CodeKind::Function;
        if (!owner_.empty() && !owner_.ends_with("::")) return CodeKind::Field;
        return CodeKind::Unknown;
    }
    bool hasSuggestionDetail(int hovered = -1) const {
        const auto index = std::size_t(hovered < 0 ? choice : hovered);
        return index < semantic_.size() && !semantic_[index].detail.empty();
    }
    std::string_view hint(int hovered = -1) const {
        if (!choices.empty()) {
            auto i = std::size_t(hovered < 0 ? choice : hovered);
            if (i < semantic_.size() && !semantic_[i].detail.empty()) return semantic_[i].detail;
            const auto& candidate = choices[hovered < 0 ? choice : hovered];
            if (schemaChoices_) {
                auto source = std::string_view(text);
                return SchemaCatalog::shared().hint(path, source.substr(0, prefix_), candidate, source.substr(cursor));
            }
            if (!owner_.empty() && !owner_.ends_with('.') && !owner_.ends_with(':'))
                return WidgetCompletion::hint(owner_, candidate);
            auto key = owner_;
            key.append(candidate, 0, lua_ ? candidate.find('(') : candidate.npos);
            return hints_.signature(key);
        }
        if (json_ || (cursor && lexicalColor(cursor - 1))) return {};
        const auto start = begin(cursor);
        auto line = std::string_view(text).substr(start, cursor - start);
        if (auto syntax = hints_.syntax(line); !syntax.empty()) return syntax;
        auto token = cursor;
        while (token > start && (word(text[token - 1]) || text[token - 1] == '.' || text[token - 1] == ':'))
            --token;
        auto endToken = cursor;
        while (endToken < text.size() && word(text[endToken])) ++endToken;
        if (endToken > token) {
            auto exact = signature(token, endToken);
            if (!exact.empty()) return exact;
        }
        if (line.find('(') == line.npos) return {};
        auto paren = cursor;
        unsigned depth{};
        while (paren > start) {
            --paren;
            if ((text[paren] == '(' || text[paren] == ')') && lexicalColor(paren)) continue;
            if (text[paren] == ')') ++depth;
            else if (text[paren] == '(') {
                if (!depth) break;
                --depth;
            }
        }
        if (paren == start) return {};
        while (paren > start && (text[paren - 1] == ' ' || text[paren - 1] == '\t')) --paren;
        auto name = paren;
        while (name && (word(text[name - 1]) || text[name - 1] == ':' || text[name - 1] == '.')) --name;
        auto key = std::string_view(text).substr(name, paren - name);
        auto signature = this->signature(name, paren);
        if (signature.empty() && !lua_ && key.contains("::"))
            return hints_.signature(key.substr(key.rfind("::") + 2));
        return signature;
    }
    void accept() {
        if (!editable()) return choices.clear();
        if (choices.empty()) return;
        if (std::size_t(choice) < semantic_.size() && !semantic_[choice].imports.empty()) {
            const auto& selected = semantic_[choice];
            auto bounds = selected.range;
            if (!bounds) {
                auto stop = cursor;
                while (stop < text.size() && word(text[stop])) ++stop;
                bounds = LspRange{lspPosition(text, prefix_), lspPosition(text, stop)};
            }
            auto first = lspOffset(text, bounds->start), last = lspOffset(text, bounds->end);
            if (!first || !last || *first > cursor || *last < cursor || bounds->start.line != bounds->end.line)
                return choices.clear();
            LspEdit main{path, *bounds, selected.text};
            LspChange::Edits edits;
            for (const auto& extra : selected.imports) edits.push_back(&extra);
            edits.push_back(&main);
            LspChange plan{{}, *last, *last};
            if (!plan.prepare(text, edits)) return choices.clear();
            commit(std::move(plan.change), "Complete and import");
            move(plan.cursor);
            return;
        }
        if (std::size_t(choice) < semantic_.size() && semantic_[choice].range) {
            const auto bounds = *semantic_[choice].range;
            auto first = lspOffset(text, bounds.start), last = lspOffset(text, bounds.end);
            if (!first || !last || *first > cursor || *last < cursor || bounds.start.line != bounds.end.line)
                return choices.clear();
            anchor = *first;
            cursor = *last;
            return replace(choices[choice]);
        }
        while (cursor < text.size() && word(text[cursor])) ++cursor;
        anchor = prefix_;
        replace(choices[choice]);
    }
    Status open(const std::filesystem::path& file, bool discard = false) {
        if (!discard && dirty()) return fail("Save or undo your file changes first");
        auto bytes = storage().read(file);
        if (!bytes) return fail(bytes.error());
        if (bytes->contains('\0')) return fail("Expected a text file");
        storage().preview(file);
        bool same = file == path;
        crlf_ = bytes->contains("\r\n");
        bom_ = bytes->starts_with("\xef\xbb\xbf");
        if (bom_) bytes->erase(0, 3);
        auto incoming = normalize(std::move(*bytes));
        if (!discard && same && original_ == incoming) return {};
        install(file, std::move(incoming));
        return {};
    }
    void install(const std::filesystem::path& file, std::string incoming) {
        path = file;
        text = original_ = std::move(incoming);
        lua_ = path.extension() == ".lua";
        json_ = path.extension() == ".json" || path.extension() == ".mat";
        move(0);
        index_.reset();
        history_.reset();
        blocks_ = {};
        dictionary();
    }
    const std::string& original() const { return original_; }
    std::string encode(const std::string& content) const {
        std::string out = bom_ ? "\xef\xbb\xbf" : "";
        for (char c : content) {
            if (crlf_ && c == '\n') out += '\r';
            out += c;
        }
        return out;
    }
    void acceptSaved(std::string bytes) {
        if (bom_) bytes.erase(0, 3);
        auto saved = normalize(std::move(bytes));
        if (saved != text) {
            history_.append("Sync file", TextChange{0, text, saved});
            index_.reset();
            text = std::move(saved);
            move(std::min(cursor, text.size()));
        }
        original_ = text;
        history_.markSaved();
        compared_ = 0;
        dictionary();
    }
    Status write() {
        if (!editable()) return fail(readOnlyReason());
        if (path.empty()) return fail("No file selected");
        auto file = storage().read(path);
        if (!file || *file != encode(original_))
            return fail("File changed on disk. Copy your changes before reloading.");
        if (auto result = storage().write(path,*file,encode(text)); !result) return result;
        original_ = text;
        history_.markSaved();
        compared_ = 0;
        dictionary();
        return {};
    }

  public:
    unsigned token(std::size_t& i, std::size_t stop) const {
        if (auto color = blocks_.color(text, lua_, history_.head(), i, stop, json_)) return color;
        auto start = i;
        char first = text[i];
        i = next(i);
        if ((json_ && first == '-') || (first >= '0' && first <= '9')) {
            if (!json_ && first == '0' && i < stop && (text[i] == 'x' || text[i] == 'X')) {
                ++i;
                while (i < stop && (std::isxdigit(static_cast<unsigned char>(text[i])) ||
                       (!lua_ && text[i] == '\'' && i + 1 < stop && std::isxdigit(static_cast<unsigned char>(text[i+1]))))) ++i;
                return Palette::codeNumber;
            }
            auto digits = [&] {
                while (i < stop && (std::isdigit(static_cast<unsigned char>(text[i])) ||
                       (!json_ && !lua_ && text[i] == '\'' && i + 1 < stop && std::isdigit(static_cast<unsigned char>(text[i+1]))))) ++i;
            };
            digits();
            if (i < stop && text[i] == '.') {
                ++i;
                digits();
            }
            if (i < stop && (text[i] == 'e' || text[i] == 'E')) {
                ++i;
                if (i < stop && (text[i] == '+' || text[i] == '-')) ++i;
                digits();
            }
            if (!json_ && !lua_ && i < stop && std::string_view("uUfFlL").contains(text[i])) ++i;
            return Palette::codeNumber;
        }
        if ((first == '^' || first == '[' || first == ':') &&
            hints_.reflectionOperator(std::string_view(text).substr(start, stop - start))) {
            i = start + 2;
            return Palette::codeKeyword;
        }
        if (word(first)) {
            while (i < stop && word(text[i])) ++i;
            auto value = std::string_view(text).substr(start, i - start);
            if (keywords_.contains(value)) return Palette::codeKeyword;
            if (json_) return Palette::codeText;
            if (lua_ && (value == "ui" || value == "self" || value == "editor")) return Palette::codeProperty;
            if (start && (text[start-1] == '.' || (lua_ && text[start-1] == ':')) &&
                (i == stop || text[i] != '(')) return Palette::codeProperty;
            if (std::isdigit(static_cast<unsigned char>(first))) return Palette::codeNumber;
            if (first >= 'A' && first <= 'Z') return Palette::codeType;
            if (i < stop && text[i] == '(') return Palette::codeFunction;
        }
        return Palette::codeText;
    }
};
}
