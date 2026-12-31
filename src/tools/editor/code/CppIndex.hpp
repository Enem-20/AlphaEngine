#pragma once

#include "CppSymbols.hpp"
#include "LspClient.hpp"
#include <deque>
#include <map>
#include <utility>

namespace Editor {
// One active translation unit and a bounded set of unsaved drafts. A project
// search owns at most one extra file at a time and advances only from poll().
class CppIndex {
    using Path = std::filesystem::path;
    using Reply = LspClient::Reply;
    struct Source {
        std::string text;
        CppSymbols symbols;
        explicit Source(std::string_view input) : text(input), symbols(text) {}
        std::string_view name(const CppSymbols::Token& token) const {
            return std::string_view(text).substr(token.begin, token.end - token.begin);
        }
        std::string detail(const CppSymbols::Token& token) const;
    };
    struct Search {
        std::filesystem::recursive_directory_iterator next;
        std::string name;
        Reply reply;
        unsigned entries{}, files{};
        std::size_t bytes{};
        void collect(const Path& file, const Source& source);
    };
    Path root_, active_;
    std::map<Path, Source> documents_;
    std::deque<Reply> replies_;
    std::optional<Search> search_;
    std::optional<std::vector<SemanticToken>> highlights_;
    bool limited_{};

    void advance();

public:
    explicit CppIndex(Path root) : root_(std::move(root)) {}
    bool matches(const Path& root) const { return root_ == root; }
    std::string_view status() const;
    void retain(const std::vector<Path>& files);
    void sync(const Path& file, std::string_view text, bool active);
    void cancel(LspAction action);
    void invalidate();
    static bool supports(LspAction action);
    void request(LspAction action, LspPosition at, std::string prefix);
    auto takeSemantics() { return std::exchange(highlights_, {}); }
    const std::vector<LspIssue>& diagnostics() const;
    std::optional<Reply> poll();
};
}
