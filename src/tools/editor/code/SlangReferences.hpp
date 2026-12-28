#pragma once

#include "LspClient.hpp"
#include <utility>

namespace Editor {
class SlangReferences {
    using Path = std::filesystem::path;
    struct State;
    std::unique_ptr<State> state_;

  public:
    using Draft = std::pair<Path, std::string>;
    SlangReferences();
    ~SlangReferences();
    void start(const Path& root, const Path& build, const Path& file, LspPosition at, std::string symbol,
               std::string replacement, std::vector<Draft> drafts);
    void cancel();
    bool busy() const;
    std::optional<LspClient::Reply> poll();
};
}
