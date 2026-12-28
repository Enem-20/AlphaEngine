#pragma once

#include <Alpha/Engine/SaveFile.hpp>
#include <Alpha/Engine/GameUI.hpp>
#include <algorithm>
#include <cctype>
#include <set>
#include <sstream>
#include "UndoTree.hpp"
#include "CodeLanguages.hpp"
#include "CodeBlocks.hpp"
#include "LspTypes.hpp"
#include "WidgetCompletion.hpp"

namespace Editor {
using namespace Alpha::Engine;

class CodeDocument {
    struct Change {
        std::size_t pos;
        std::string before, after;
    };
    UndoTree<Change, 256> history_;
    std::string original_;
    std::set<std::string, std::less<>> words_, keywords_;
    CodeHints hints_;
    mutable CodeBlocks blocks_;
    std::string owner_;
    std::size_t prefix_{};
    std::vector<CodeSuggestion> semantic_;
    mutable unsigned indexed_{};
    mutable int widest_{};
    mutable std::vector<std::size_t> lines_;
    const auto& lines() const {
        if (indexed_ != history_.head() || lines_.empty()) {
            lines_.assign(1, 0);
            widest_ = 0;
            int width = 0;
            for (std::size_t i = 0; i < text.size(); ++i) {
                if (text[i] == '\n') {
                    lines_.push_back(i + 1);
                    widest_ = std::max(widest_, width);
                    width = 0;
                } else if (!continuation(text[i])) width += text[i] == '\t' ? 4 : 1;
            }
            widest_ = std::max(widest_, width);
            indexed_ = history_.head();
        }
        return lines_;
    }
    bool crlf_{}, bom_{}, lua_{}, json_{};
    static bool continuation(char c) { return (static_cast<unsigned char>(c) & 192) == 128; }
    void dictionary() {
        EditorLanguages::load({path, words_, hints_, text}, keywords_, lua_, json_);
        if (json_) return;
        for (std::size_t i = 0; i < text.size();) {
            if (!word(text[i])) {
                ++i;
                continue;
            }
            auto from = i++;
            while (i < text.size() && word(text[i])) ++i;
            if (i - from > 1 && !std::isdigit(static_cast<unsigned char>(text[from])))
                words_.insert(text.substr(from, i - from));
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
        auto key = std::string(before.substr(first)) + (text[at - 1] == ':' ? ':' : '.');
        return std::string(hints_.owner(key, before.substr(0, first), history_.head(), pointer));
    }
    void applyEdit(std::size_t pos, std::size_t length, const std::string& value, unsigned revision) {
        auto affected = [&](std::size_t size) {
            auto first = begin(pos);
            return std::string_view(text).substr(first, end(pos + size) - first);
        };
        if (lua_) hints_.luaDeclarations(affected(length), true);
        text.replace(pos, length, value);
        if (lua_) hints_.luaDeclarations(affected(value.size()), false);
        blocks_.invalidate(text, pos, revision);
        move(pos + value.size());
    }

  public:
    std::filesystem::path path;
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
    bool dirty() const { return text != original_; }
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
    int column(std::size_t at) const {
        int n = 0;
        for (auto i = begin(at); i < at; i = next(i)) n += text[i] == '\t' ? 4 : 1;
        return n;
    }
    std::size_t atColumn(std::size_t start, int col) const {
        auto i = start;
        while (i < text.size() && text[i] != '\n' && col > 0) {
            col -= text[i] == '\t' ? 4 : 1;
            i = next(i);
        }
        return i;
    }
    int maxColumns() const {
        lines();
        return widest_;
    }
    int lineCount() const { return int(lines().size()); }
    int row(std::size_t at) const {
        const auto& index = lines();
        return int(std::upper_bound(index.begin(), index.end(), at) - index.begin()) - 1;
    }
    std::size_t lineStart(int line) const { return lines()[std::clamp(line, 0, lineCount() - 1)]; }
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
        cursor = at;
        if (!extend) anchor = at;
        choices.clear();
        semantic_.clear();
    }
    std::string selection() const {
        return text.substr(std::min(anchor, cursor), std::max(anchor, cursor) - std::min(anchor, cursor));
    }
    void replace(std::string value) {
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
        auto& change = history_.append(std::move(label), Change{pos, std::move(before), std::move(value)});
        applyEdit(pos, change.before.size(), change.after, history_.head());
    }
    const auto& history() const { return history_; }
    void checkout(unsigned id) {
        history_.visit(id, [&](const Change& change, bool forward) {
            const auto& from = forward ? change.before : change.after;
            const auto& to = forward ? change.after : change.before;
            applyEdit(change.pos, from.size(), to, id);
        });
    }
    void undo(bool redo = false) { checkout(history_.target(redo)); }
    void suggest(bool force = false) {
        choices.clear();
        semantic_.clear();
        choice = 0;
        prefix_ = cursor;
        while (prefix_ && word(text[prefix_ - 1])) --prefix_;
        auto prefix = text.substr(prefix_, cursor - prefix_);
        if (force) dictionary();
        owner_.clear();
        auto source = std::string_view(text);
        if (!json_ && cursor) {
            auto pos = cursor - 1;
            if (blocks_.color(source, lua_, history_.head(), pos, cursor) == Palette::codeComment) return;
        }
        if (WidgetCompletion::suggest(source.substr(0, prefix_), prefix, lua_, json_, owner_, choices)) return;
        if (!json_) owner_ = memberOwner(prefix_);
        if (owner_.empty()) owner_ = hints_.scope(source.substr(0, prefix_));
        if (hints_.complete(owner_, prefix, choices)) return;
        if (!force && prefix.size() < 2) return;
        for (auto it = words_.lower_bound(prefix); it != words_.end() && it->starts_with(prefix); ++it)
            if (*it != prefix) choices.push_back(*it);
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
        if (items.empty() || choice != 0 || cursor < prefix_ || anchor != cursor) return;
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
    std::string_view hint(int hovered = -1) const {
        if (!choices.empty()) {
            auto i = std::size_t(hovered < 0 ? choice : hovered);
            if (i < semantic_.size() && !semantic_[i].detail.empty()) return semantic_[i].detail;
            const auto& candidate = choices[hovered < 0 ? choice : hovered];
            if (!owner_.empty() && !owner_.ends_with('.') && !owner_.ends_with(':'))
                return WidgetCompletion::hint(owner_, candidate);
            auto key = owner_;
            key.append(candidate, 0, lua_ ? candidate.find('(') : candidate.npos);
            return hints_.signature(key);
        }
        if (json_) return {};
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
        auto paren = cursor;
        unsigned depth{};
        while (paren > start) {
            --paren;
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
        if (choices.empty()) return;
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
        auto bytes = readDocumentFile(file);
        if (!bytes) return fail(bytes.error());
        if (bytes->contains('\0')) return fail("Expected a text file");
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
        history_.reset();
        blocks_ = {};
        WidgetSymbols::shared().refresh();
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
            history_.append("Sync file", Change{0, text, saved});
            text = std::move(saved);
            move(std::min(cursor, text.size()));
        }
        original_ = text;
        history_.markSaved();
        dictionary();
    }
    Status write() {
        if (path.empty()) return fail("No file selected");
        auto file = readDocumentFile(path);
        if (!file || *file != encode(original_))
            return fail("File changed on disk. Copy your changes before reloading.");
        if (auto result = writeDocumentFile(path, encode(text)); !result) return result;
        original_ = text;
        history_.markSaved();
        dictionary();
        return {};
    }

  public:
    unsigned token(std::size_t& i, std::size_t stop) const {
        if (!json_)
            if (auto color = blocks_.color(text, lua_, history_.head(), i, stop)) return color;
        auto start = i;
        char first = text[i];
        i = next(i);
        if (!json_ && (lua_ ? first == '-' : first == '/') && i < stop && text[i] == first) {
            i = stop;
            return Palette::codeComment;
        }
        if (first == '"' || (!json_ && first == '\'')) {
            while (i < stop) {
                char c = text[i++];
                if (c == first) {
                    if (json_) {
                        auto after = text.find_first_not_of(" \t\r\n", i);
                        if (after != std::string::npos && text[after] == ':') return Palette::codeProperty;
                    }
                    break;
                }
                if (c == '\\' && i < stop) ++i;
            }
            return Palette::codeString;
        }
        if ((json_ && first == '-') || (first >= '0' && first <= '9')) {
            if (!json_ && first == '0' && i < stop && (text[i] == 'x' || text[i] == 'X')) {
                ++i;
                while (i < stop && std::isxdigit(static_cast<unsigned char>(text[i]))) ++i;
                return Palette::codeNumber;
            }
            auto digits = [&] {
                while (i < stop && text[i] >= '0' && text[i] <= '9') ++i;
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
