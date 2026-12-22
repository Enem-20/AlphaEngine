#pragma once

#include <Alpha/Engine/SaveFile.hpp>
#include <Alpha/Engine/GameUI.hpp>
#include <algorithm>
#include <cctype>
#include <set>
#include <sstream>
#include "UndoTree.hpp"
#include "CodeHints.hpp"
#include <Alpha/Engine/Authoring/DialogueGraphLocales.hpp>

namespace Editor {
using Alpha::Engine::Authoring::DialogueGraphLocales;
using Alpha::Engine::Authoring::DialogueProfile;
using Alpha::Engine::Authoring::DialogueGraphData;
using Alpha::Engine::Authoring::JsonSource;
using namespace Alpha::Engine;

class CodeDocument {
    struct Change {
        std::size_t pos;
        std::string before, after;
    };
    UndoTree<Change, 256> history_;
    DialogueGraphLocales locales_;
    std::string original_;
    std::set<std::string, std::less<>> words_, keywords_;
    CodeHints hints_;
    std::string owner_;
    std::size_t prefix_{};
    mutable unsigned indexed_{};
    mutable std::vector<std::size_t> lines_;
    const auto& lines() const {
        if (indexed_ != history_.head() || lines_.empty()) {
            lines_.assign(1, 0);
            for (auto i = text.find('\n'); i != text.npos; i = text.find('\n', i + 1))
                lines_.push_back(i + 1);
            indexed_ = history_.head();
        }
        return lines_;
    }
    bool crlf_{}, bom_{}, lua_{}, json_{};
    static bool continuation(char c) { return (static_cast<unsigned char>(c) & 192) == 128; }
    void dictionary() {
        keywords_.clear();
        auto keys = lua_ ? "and break do else elseif end false for function if in local nil not or repeat "
                           "return then true until while"
                         : "auto bool break case class const constexpr continue default do else enum false "
                           "float for if int namespace public private return static struct template true "
                           "unsigned using void while include define endif pragma";
        auto add = [](auto& target, const char* source) {
            std::istringstream stream(source);
            for (std::string word; stream >> word;)
                target.insert(word);
        };
        add(keywords_, json_ ? "true false null" : keys);
        words_ = keywords_;
        if (json_) {
            if (path.filename().string().ends_with(".ui.json"))
                add(words_, "parent anchorMin anchorMax pivot position sizeDelta compact color visible sprite spriteSize spriteFill text border "
                            "normal highlighted selected pressed disabled fade align vertical fontSize "
                            "padding spacing alignment controlHeight expandHeight minFontSize wrapText $pixelScale");
            else if (path.parent_path().filename() == "dialogues")
                add(words_, "characters id name nodes characterId sentences options text nextId entry alternate action");
            else if (path.extension() == ".mat")
                add(words_, "texture shader blend filter r g b a offsetU offsetV scaleU scaleV parameters components variants state alpha additive linear nearest");
            else if (path.filename() == "limits.json")
                add(words_, "objects componentBytes objectNameBytes scriptArgumentBytes widgets vertices "
                            "triangles drawCommands luaBytes luaInstances resources resourceBytes desktop "
                            "ps1 dynamic");
            else if (path.filename() == "scenes.json" || path.parent_path().filename() == "scenes")
                add(words_,
                    "scenes objects id parent name role Player Block Exit Camera Cube Pyramid x y z rx ry rz "
                    "width height depth scaleX scaleY scaleZ unitAlias unitScale color material origin components type fields value Health PlayerInput player Velocity Spin Camera3D priority");
            else if (path.parent_path().filename() == "ui")
                add(words_,
                    "type children Column Text Button ProgressBar Slider Image id text color onClick "
                    "value min max step font fontSize align anchor padding gap width height background "
                    "referenceWidth referenceHeight window order script interactable");
            return;
        }
        if (lua_) {
            if (path.parent_path().filename() == "editor")
                add(words_, "Panel panel background accent textColor button hierarchyWidth inspectorWidth "
                            "bottomHeight action Focus Fit Grid Snap Create Build Undo Redo "
                            "editor layout Draw Toolbar StatusBar Hierarchy Project Scene Inspector Console "
                            "Output print "
                            "History Row Column "
                            "Tabs Custom Field Space Panel describe history checkout historyId savedId head "
                            "selection selected "
                            "scene sceneName sceneCount count componentAt componentType componentCount "
                            "component fieldAt fieldCount "
                            "newObject object id parent setParent childAt childCount removeComponent select "
                            "camera zoom distance active enabled "
                            "visible split gap padding "
                            "run pressed mouseX mouseY wheel held key open file fileCount typeCount code "
                            "editing replaceCode log "
                            "fill outline label field button draw header playing paused frame New New2D "
                            "New3D NewChild Unparent Delete DeleteScene "
                            "Duplicate AddComponent TogglePlay Pause Step Play Stop Save EditorUI Scripts "
                            "Project Files Reload UndoScene "
                            "RedoScene SaveScene Preview NewComponent NewScript NewShader NewUI NewMaterial NewDialogue");
            add(words_,
                "ui mount bind state set get onClick onChange createObject destroyObject findObject "
                "addComponent getComponent self Awake Start Update OnEnable OnDisable OnDestroy string "
                "format math assert Label Icon");
        } else if (path.extension() == ".slang" || path.extension() == ".slangh") {
            add(words_, "float2 float3 float4 float4x4 half Texture2D SamplerState Sample lerp normalize "
                        "saturate mul dot shade tint");
        } else
            add(words_, "Alpha Engine Runtime Status GameObject Transform Game createObject destroyObject "
                        "getComponent addComponent addBehaviour frame tick");
#if ALPHA_HAS_STATIC_REFLECTION
        auto reflect = [&]<class T> {
            using namespace std::meta;
            words_.emplace(identifier_of(^^T));
            static constexpr auto fields =
                std::define_static_array(nonstatic_data_members_of(^^T, access_context::unprivileged()));
            template for (constexpr auto member : fields) words_.emplace(identifier_of(member));
        };
        [&]<class Canvas> {
            if constexpr (requires { Canvas::eachType(reflect); })
                Canvas::eachType(reflect);
            else
                add(words_, "Canvas RectTransform Button ProgressBar Slider");
        }.template operator()<UI::GameCanvas>();
#endif
        hints_.load(path, words_);
        for (std::size_t i = 0; i < text.size();) {
            if (!word(text[i])) {
                ++i;
                continue;
            }
            auto from = i++;
            while (i < text.size() && word(text[i]))
                ++i;
            if (i - from > 1 && !std::isdigit(static_cast<unsigned char>(text[from])))
                words_.insert(text.substr(from, i - from));
        }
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
    bool dirty() const { return text != original_; }
    std::size_t next(std::size_t i) const {
        if (i >= text.size())
            return text.size();
        while (++i < text.size() && continuation(text[i])) {
        }
        return i;
    }
    std::size_t prev(std::size_t i) const {
        if (!i)
            return 0;
        while (--i && continuation(text[i])) {
        }
        return i;
    }
    std::size_t begin(std::size_t i) const { return i ? text.rfind('\n', i - 1) + 1 : 0; }
    std::size_t end(std::size_t i) const { return std::min(text.size(), text.find('\n', i)); }
    int column(std::size_t at) const {
        int n = 0;
        for (auto i = begin(at); i < at; i = next(i))
            n += text[i] == '\t' ? 4 : 1;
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
                else while (pos < stop && pos - start < 4 && text[pos] == ' ') ++pos;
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
        bool pair = to < text.size() && ((open == '{' && text[to] == '}') ||
                    (open == '(' && text[to] == ')') || (open == '[' && text[to] == ']'));
        bool deepen = open == '{' || open == '(' || open == '[' ||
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
        if (!extend)
            anchor = at;
        choices.clear();
    }
    std::string selection() const {
        return text.substr(std::min(anchor, cursor), std::max(anchor, cursor) - std::min(anchor, cursor));
    }
    void replace(std::string value) {
        if (value.empty() && cursor == anchor)
            return;
        auto pos = std::min(cursor, anchor);
        auto before = selection();
        if (value == before) {
            move(pos + value.size());
            return;
        }
        const auto& sample = value.empty() ? before : value;
        auto end = std::min<std::size_t>(24, sample.size());
        while (end < sample.size() && end && continuation(sample[end]))
            --end;
        auto fragment = sample.substr(0, end);
        for (char& c : fragment)
            if (c == '\n' || c == '\t')
                c = ' ';
        if (sample.size() > end)
            fragment += "...";
        std::string label = before.empty() ? "Insert " : value.empty() ? "Delete " : "Replace with ";
        label += sample == "\n" ? "newline" : "'" + fragment + "'";
        auto& change = history_.append(std::move(label), Change{pos, std::move(before), std::move(value)});
        text.replace(pos, change.before.size(), change.after);
        move(pos + change.after.size());
    }
    const auto& history() const { return history_; }
    void checkout(unsigned id) {
        history_.visit(id, [&](const Change& change, bool forward) {
            const auto& from = forward ? change.before : change.after;
            const auto& to = forward ? change.after : change.before;
            text.replace(change.pos, from.size(), to);
            move(change.pos + to.size());
        });
    }
    void undo(bool redo = false) { checkout(history_.target(redo)); }
    void suggest(bool force = false) {
        choices.clear();
        choice = 0;
        prefix_ = cursor;
        while (prefix_ && word(text[prefix_ - 1]))
            --prefix_;
        auto prefix = text.substr(prefix_, cursor - prefix_);
        owner_.clear();
        if (lua_ && prefix_ && (text[prefix_-1] == ':' || text[prefix_-1] == '.')) {
            auto first = prefix_ - 1;
            while (first && word(text[first-1])) --first;
            owner_ = text.substr(first, prefix_ - first);
        }
        if (force) dictionary();
        if (hints_.complete(owner_, prefix, choices)) return;
        if (!force && prefix.size() < 2) return;
        for (auto it = words_.lower_bound(prefix); it != words_.end() && it->starts_with(prefix); ++it)
            if (*it != prefix)
                choices.push_back(*it);
    }
    std::string_view hint() const {
        if (json_) return {};
        if (!choices.empty()) {
            auto signature = hints_.signature(owner_ + choices[choice]);
            return signature.empty() ? hints_.signature(choices[choice]) : signature;
        }
        const auto start = begin(cursor);
        auto line = std::string_view(text).substr(start, cursor - start);
        auto opening = line.rfind('(');
        if (opening == line.npos) return {};
        auto paren = start + opening;
        auto args = line.substr(opening);
        if (args.contains(')')) return {};
        auto name = paren;
        while (name && (word(text[name-1]) || text[name-1] == ':' || text[name-1] == '.')) --name;
        auto key = std::string_view(text).substr(name, paren-name);
        auto signature = hints_.signature(key);
        return signature.empty() ? hints_.signature(key.substr(key.find_last_of(".:")+1)) : signature;
    }
    void accept() {
        if (choices.empty())
            return;
        while (cursor < text.size() && word(text[cursor]))
            ++cursor;
        anchor = prefix_;
        replace(choices[choice]);
    }
    Status open(const std::filesystem::path& file, bool discard = false) {
        if (!discard && dirty())
            return fail("Save or undo your file changes first");
        auto bytes = readDocumentFile(file);
        if (!bytes)
            return fail(bytes.error());
        if (bytes->contains('\0'))
            return fail("Expected a text file");
        bool same = file == path;
        crlf_ = bytes->contains("\r\n");
        bom_ = bytes->starts_with("\xef\xbb\xbf");
        if (bom_)
            bytes->erase(0, 3);
        auto incoming = normalize(std::move(*bytes));
        if (!discard && same && original_ == incoming)
            return {};
        path = file;
        text = original_ = std::move(incoming);
        lua_ = path.extension() == ".lua";
        json_ = path.extension() == ".json" || path.extension() == ".mat";
        move(0);
        history_.reset();
        locales_ = {};
        dictionary();
        return {};
    }
    Status save(std::span<CodeDocument*> opened = {}) {
        if (path.empty())
            return fail("No file selected");
        if (!DialogueProfile::accepts(path)) return write();
        auto profile = DialogueProfile::load(path);
        if (!profile) return fail(profile.error());
        if (profile->locales.empty()) return write();
        using Path = std::filesystem::path;
        std::map<Path, CodeDocument*> docs{{path, this}};
        for (auto* doc : opened)
            if (doc->dirty() && std::ranges::contains(profile->locales, doc->path)) docs[doc->path] = doc;
        std::map<Path, DialogueGraphLocales::Translation> translations;
        for (const auto& [file, doc] : docs)
            translations.try_emplace(file, doc->original_, doc->text, doc->locales_,
                                     doc->history_.head(), doc->history_.saved());
        return DialogueGraphLocales::save(*profile, translations,
            [&](const Path& file, const auto& source) { return docs.at(file)->encode(source); },
            [&](const Path& file, auto bytes) { docs.at(file)->acceptSaved(std::move(bytes)); });
    }

  private:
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
            history_.append("Sync dialogue", Change{0, text, saved});
            text = std::move(saved);
            move(std::min(cursor, text.size()));
            locales_ = {};
        }
        original_ = text;
        history_.markSaved();
        dictionary();
    }
    Status write() {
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
        auto start = i;
        char first = text[i];
        i = next(i);
        if (!json_ && (lua_ ? first == '-' : first == '/') && i < stop && text[i] == first) {
            i = stop;
            return 0x82a579;
        }
        if (first == '"' || (!json_ && first == '\'')) {
            while (i < stop) {
                char c = text[i++];
                if (c == first) {
                    if (json_) {
                        auto after = text.find_first_not_of(" \t\r\n", i);
                        if (after != std::string::npos && text[after] == ':')
                            return 0x9cdcfe;
                    }
                    break;
                }
                if (c == '\\' && i < stop)
                    ++i;
            }
            return 0xe6ac88;
        }
        if (json_ && (first == '-' || (first >= '0' && first <= '9'))) {
            auto digits = [&] {
                while (i < stop && text[i] >= '0' && text[i] <= '9')
                    ++i;
            };
            digits();
            if (i < stop && text[i] == '.') {
                ++i;
                digits();
            }
            if (i < stop && (text[i] == 'e' || text[i] == 'E')) {
                ++i;
                if (i < stop && (text[i] == '+' || text[i] == '-'))
                    ++i;
                digits();
            }
            return 0xb7d69a;
        }
        if (word(first)) {
            while (i < stop && word(text[i]))
                ++i;
            auto value = std::string_view(text).substr(start, i - start);
            if (keywords_.contains(value))
                return 0x84b9ed;
            if (json_)
                return 0xd6d6d6;
            if (std::isdigit(static_cast<unsigned char>(first)))
                return 0xb7d69a;
            if (first >= 'A' && first <= 'Z')
                return 0x63d0b6;
            if (i < stop && text[i] == '(')
                return 0xe7d394;
        }
        return 0xd6d6d6;
    }
};
}
