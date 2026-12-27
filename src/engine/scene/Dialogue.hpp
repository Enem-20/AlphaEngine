#pragma once

#include <Alpha/Json/Json.hpp>
#include <algorithm>
#include <span>
#include <string_view>
#include <initializer_list>
#include <map>
#include <string>
#include <vector>

namespace Alpha::Engine {
class Dialogue {
  public:
    struct Locale {
        std::string_view name, source;
    };

    struct Reply {
        std::string id, text, alternate, action;
    };

    struct Line {
        std::string speaker, next;
        bool entry{};
        std::vector<std::string> sentences;
        std::vector<Reply> replies;
    };

  private:
    using Dictionary = std::map<std::string, Line, std::less<>>;
    std::vector<Dictionary> books_;
    std::vector<std::string> locales_;
    std::string entry_;
    std::string current_;
    std::vector<std::string> entries_;
    size_t sentence_{};
    size_t selected_{};
    size_t language_{};

    static bool load(Dictionary& book, std::string_view source) {
        using Alpha::Json::Array;
        using Alpha::Json::Codec;
        using Alpha::Json::Value;
        auto doc = Codec{}.parse(source);
        if (!doc)
            return false;
        auto text = [](const Value& obj, const char* key) {
            auto* v = obj.find(key);
            return v && v->getIf<std::string>() ? *v->getIf<std::string>() : std::string{};
        };
        auto list = [](const Value& obj, const char* key) -> const Array* {
            auto* v = obj.find(key);
            return v ? v->getIf<Array>() : nullptr;
        };
        auto* characters = list(*doc, "characters");
        auto* nodes = list(*doc, "nodes");
        if (!characters || !nodes)
            return false;
        std::map<std::string, std::string> names;
        for (const auto& c : *characters)
            if (text(c, "id").empty() || !names.emplace(text(c, "id"), text(c, "name")).second)
                return false;
        for (const auto& entry : *nodes) {
            auto key = text(entry, "id");
            auto speaker = names.find(text(entry, "characterId"));
            auto* sentences = list(entry, "sentences");
            auto* replies = list(entry, "options");
            if (key.empty() || !sentences || sentences->empty() || !replies || speaker == names.end() ||
                book.contains(key))
                return false;
            auto& node = book[key];
            node.speaker = speaker->second;
            node.next = text(entry, "nextId");
            if (auto* flag = entry.find("entry")) {
                auto* enabled = flag->getIf<bool>();
                if (!enabled)
                    return false;
                node.entry = *enabled;
            }
            for (const auto& item : *sentences) {
                auto* sentence = item.getIf<std::string>();
                if (!sentence || sentence->empty())
                    return false;
                node.sentences.push_back(*sentence);
            }
            for (const auto& option : *replies) {
                Reply r{text(option, "id"), text(option, "text"), text(option, "alternate"),
                        text(option, "action")};
                if (r.text.empty() || (r.id.empty() == r.action.empty()) ||
                    (r.id.empty() && !r.alternate.empty()))
                    return false;
                node.replies.push_back(std::move(r));
            }
        }
        for (const auto& [_, node] : book) {
            if (!node.next.empty() && (!book.contains(node.next) || !node.replies.empty()))
                return false;
            for (const auto& r : node.replies)
                if ((!r.id.empty() && !book.contains(r.id)) ||
                    (!r.alternate.empty() && !book.contains(r.alternate)))
                    return false;
        }
        return !book.empty();
    }

    void enter(std::string id) {
        current_ = std::move(id);
        sentence_ = selected_ = 0;
    }

  public:
    bool prepare(std::string_view entry, std::span<const Locale> locales) {
        if (entry.empty() || locales.empty())
            return false;
        std::vector<Dictionary> books(locales.size());
        std::vector<std::string> names;
        for (size_t i = 0; i < locales.size(); ++i) {
            const auto& locale = locales[i];
            auto& book = books[i];
            if (locale.name.empty() || std::ranges::find(names, locale.name) != names.end() ||
                !load(book, locale.source) || !book.contains(entry) || book.size() != books.front().size())
                return false;
            names.emplace_back(locale.name);
            if (!i)
                continue;
            for (const auto& [id, left] : books.front()) {
                auto found = book.find(id);
                if (found == book.end())
                    return false;
                const auto& right = found->second;
                if (left.entry != right.entry || left.next != right.next ||
                    left.replies.size() != right.replies.size() ||
                    left.sentences.size() != right.sentences.size())
                    return false;
                for (size_t j = 0; j < left.replies.size(); ++j)
                    if (left.replies[j].id != right.replies[j].id ||
                        left.replies[j].action != right.replies[j].action ||
                        left.replies[j].alternate != right.replies[j].alternate)
                        return false;
            }
        }
        entries_.clear();
        for (const auto& [id, line] : books.front())
            if (line.entry)
                entries_.push_back(id);
        if (entries_.empty())
            entries_.emplace_back(entry);
        entry_ = entry;
        books_ = std::move(books);
        locales_ = std::move(names);
        language_ = 0;
        close();
        return true;
    }

    bool prepare(std::string_view entry, std::initializer_list<Locale> locales) {
        return prepare(entry, std::span<const Locale>(locales));
    }
    std::string_view language() const { return locales_.empty() ? std::string_view{} : locales_[language_]; }
    bool language(std::string_view name) {
        auto it = std::ranges::find(locales_, name);
        if (it == locales_.end())
            return false;
        language_ = it - locales_.begin();
        return true;
    }
    void switchLanguage() {
        if (!books_.empty())
            language_ = (language_ + 1) % books_.size();
    }
    bool start(std::string_view id = {}) {
        if (id.empty())
            id = entry_;
        if (books_.empty() || !books_.front().contains(id))
            return false;
        enter(std::string(id));
        return true;
    }
    void close() { enter({}); }
    bool active() const { return !current_.empty(); }
    const std::string& id() const { return current_; }
    const Line& line() const {
        static const Line empty{};
        return active() ? books_[language_].at(current_) : empty;
    }
    const std::string& text() const {
        static const std::string empty;
        return active() ? line().sentences[sentence_] : empty;
    }
    bool last() const { return sentence_ + 1 == line().sentences.size(); }
    size_t choices() const { return last() ? line().replies.size() : 0; }
    size_t maxChoices() const {
        size_t count{};
        for (const auto& book : books_)
            for (const auto& entry : book) count = std::max(count, entry.second.replies.size());
        return count;
    }
    size_t selected() const { return selected_; }

    void select(int n) {
        int count = int(choices());
        if (count)
            selected_ = (n % count + count) % count;
    }

    std::span<const std::string> entries() const { return entries_; }
    const Line* lookup(std::string_view id) const {
        if (books_.empty())
            return nullptr;
        const auto& book = books_[language_];
        auto it = book.find(id);
        return it == book.end() ? nullptr : &it->second;
    }
    std::string_view advance(bool alternate = false) {
        if (!active())
            return {};
        if (!last())
            ++sentence_;
        else if (choices()) {
            const auto& reply = line().replies[selected_];
            enter(alternate && !reply.alternate.empty() ? reply.alternate : reply.id);
            return reply.action;
        } else
            enter(line().next);
        return {};
    }
};
}
