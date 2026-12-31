#pragma once
#include "LspServers.hpp"
#include "LspTypes.hpp"
#include <memory>
#include <vector>

namespace Editor {
class CppIndex;
// One active language per inspector. No child process or document copies while idle.
class LspClient {
    using Path = std::filesystem::path;
    struct State;
    std::unique_ptr<State> state_;
    std::unique_ptr<CppIndex> local_;

  public:
    struct Reply {
        LspAction action{};
        std::vector<CodeSuggestion> choices;
        std::vector<LspLocation> targets;
        std::vector<LspEdit> edits;
        std::string help, error;
        std::vector<CodeFix> fixes;
        std::vector<TypeHint> hints;
    };
    LspClient();
    ~LspClient();
    void start(LspLanguage language, const Path& root, const Path& build);
    void stop();
    bool ready() const;
    bool failed() const;
    bool indexing() const;
    std::string_view status() const;
    void sync(const Path& file, std::string_view text, bool active, bool saved = false);
    void retain(const std::vector<Path>& files);
    void cancel(LspAction action);
    void invalidate();
    bool supports(LspAction action) const;
    bool takeHintRefresh();
    void request(LspAction action, LspPosition at, std::string name = {}, LspPosition end = {});
    void highlight(std::string_view text);
    std::optional<std::vector<SemanticToken>> takeSemantics();
    std::optional<Reply> poll();
    const std::vector<LspIssue>& diagnostics() const;
};
}
