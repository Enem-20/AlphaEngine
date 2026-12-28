#include "SlangReferences.hpp"
#include "../project/ProjectFileIndex.hpp"
#include <condition_variable>
#include <future>
#include <map>
#include <thread>

namespace Editor {
namespace {
namespace fs = std::filesystem;
using Path = fs::path;
using Reply = LspClient::Reply;
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

struct Request {
    Path root, build, file;
    LspPosition at;
    std::string name, replacement;
    std::vector<SlangReferences::Draft> drafts;
};

bool word(unsigned char c) {
    return c == '_' || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c >= 128;
}

bool identifier(std::string_view name) {
    return !name.empty() && name.size() <= 256 && !(name[0] >= '0' && name[0] <= '9') &&
           std::ranges::all_of(name, [](unsigned char c) { return c < 128 && word(c); });
}

struct Token {
    LspLocation location;
    unsigned extra{};
    Token* definition{};
    bool declaration{}, ambiguous{};

    bool matches(const LspLocation& target) const {
        const auto& start = location.range.start;
        const auto& range = target.range;
        return start.line == range.start.line && range.start.line == range.end.line &&
               (range.start.character == start.character || range.start.character == start.character - extra) &&
               range.end.character - range.start.character == location.range.end.character - start.character &&
               location.path == target.path;
    }
};

struct Shader {
    std::string text;
    fs::file_time_type stamp;
    bool draft{}, collision{};

    bool scan(const Path& path, const Request& query, std::vector<Token>& tokens) {
        std::string_view source = text;
        LspPosition pos{};
        unsigned extra{};
        auto consume = [&](std::size_t count) {
            const auto span = source.substr(0, count);
            for (unsigned char c : span) {
                if (c == '\n') {
                    ++pos.line;
                    pos.character = extra = 0;
                } else if ((c & 0xc0) != 0x80) {
                    pos.character += 1 + (c >= 0xf0);
                    extra += c >= 0xf0;
                }
            }
            source.remove_prefix(span.size());
        };
        while (!source.empty()) {
            if (source.starts_with("//"))
                consume(source.find('\n'));
            else if (source.starts_with("/*")) {
                const auto end = source.find("*/", 2);
                if (end == source.npos) return false;
                consume(end + 2);
            } else if (source.front() == '"' || source.front() == '\'') {
                std::size_t end = 1;
                while (end < source.size() && source[end] != source.front()) {
                    if (source[end] == '\\') ++end;
                    ++end;
                }
                if (end >= source.size()) return false;
                consume(end + 1);
            } else if (word(source.front())) {
                std::size_t length = 1;
                while (length < source.size() && word(source[length])) ++length;
                const auto value = source.substr(0, length);
                const auto start = pos;
                consume(length);
                collision |= value == query.replacement;
                if (value == query.name) {
                    if (tokens.size() >= 512) return false;
                    tokens.push_back({{path, {start, pos}}, extra});
                }
            } else
                consume(1);
        }
        return true;
    }
};

class Search {
    Request& query_;
    std::stop_token stop_;
    Clock::time_point deadline_ = Clock::now() + 12s;
    std::map<Path, Shader> files_;
    std::vector<Token> tokens_;
    LspClient client_;
    std::string error_;

    bool fail(std::string message) {
        error_ = std::move(message);
        return false;
    }
    bool live() {
        if (stop_.stop_requested()) return false;
        return Clock::now() < deadline_ || fail("Slang references timed out");
    }
    bool collect() {
        std::error_code ec;
        std::size_t count{}, total{};
        for (auto& [file, text] : query_.drafts) {
            const auto path = (query_.root / file).lexically_normal();
            if (lspLanguage(path) != LspLanguage::Slang) continue;
            if (text.size() > ProjectFileIndex::maxBytes || files_.size() >= 256 ||
                (total += text.size()) > 16 * 1024 * 1024 ||
                !files_.try_emplace(path, std::move(text), fs::file_time_type{}, true).second)
                return fail("Invalid or oversized Slang draft set");
        }
        for (fs::recursive_directory_iterator i(query_.root, ec), end; !ec && i != end; i.increment(ec)) {
            if (!live()) return false;
            if (++count > 50000) return fail("Slang project search limit reached");
            const auto& path = i->path();
            const auto status = i->symlink_status(ec);
            if (ec) break;
            if (fs::is_directory(status)) {
                const auto name = path.filename();
                if (name.native().starts_with('.') ||
                    (path.parent_path() == query_.root &&
                     (name == "build" || name == "backups" || name == "external" || name == "licenses")))
                    i.disable_recursion_pending();
                continue;
            }
            if (lspLanguage(path) != LspLanguage::Slang) continue;
            if (!fs::is_regular_file(status)) return fail("Unsupported shader path");
            auto& shader = files_[path];
            shader.stamp = fileStamp(path, ec);
            if (ec) break;
            if (!shader.draft) {
                unsigned skipped{};
                if (!ProjectFileIndex::readRaw(path, shader.text, skipped, stop_))
                    return fail("Cannot read Slang source");
                if ((total += shader.text.size()) > 16 * 1024 * 1024) return fail("Slang sources exceed 16 MiB");
                if (shader.text.starts_with("\xef\xbb\xbf")) shader.text.erase(0, 3);
                std::erase(shader.text, '\r');
            }
            if (files_.size() > 2048 || !shader.scan(path, query_, tokens_))
                return fail("Incomplete Slang source or too many candidates");
        }
        if (ec) return fail("Cannot scan shader directory");
        for (const auto& [path, shader] : files_)
            if (shader.stamp == fs::file_time_type{}) return fail("Slang draft outside project sources");
        return true;
    }
    bool resolve(Token& token) {
        client_.request(LspAction::Definition, token.location.range.start);
        while (live()) {
            auto reply = client_.poll();
            if (!client_.ready()) return fail(std::string(client_.status()));
            if (!reply) {
                std::this_thread::sleep_for(1ms);
                continue;
            }
            if (!reply->error.empty()) return fail(std::move(reply->error));
            if (reply->targets.empty()) return true;
            if (reply->targets.size() == 1) {
                for (auto& candidate : tokens_) {
                    if (!candidate.matches(reply->targets.front())) continue;
                    if (token.definition) {
                        token.ambiguous = true;
                        token.definition = nullptr;
                        return true;
                    }
                    token.definition = &candidate;
                }
            }
            if (token.definition)
                token.definition->declaration = true;
            else
                token.ambiguous = true;
            return true;
        }
        return false;
    }
    bool lookup() {
        client_.start(LspLanguage::Slang, query_.root, query_.build);
        while (!client_.ready()) {
            if (!live()) return false;
            client_.poll();
            if (!client_.ready() && !client_.status().ends_with("...")) return fail(std::string(client_.status()));
            std::this_thread::sleep_for(1ms);
        }
        for (const auto& [path, shader] : files_)
            if (shader.draft) client_.sync(path, shader.text, false);
        Path active;
        for (auto& token : tokens_) {
            if (!live()) return false;
            const auto& path = token.location.path;
            if (active != path) {
                client_.sync(path, files_.at(path).text, true);
                active = path;
            }
            if (!resolve(token)) return false;
        }
        return true;
    }
    bool search(Reply& reply) {
        const bool rename = !query_.replacement.empty();
        if (!identifier(query_.name) || (rename && !identifier(query_.replacement)))
            return fail("Invalid Slang identifier");
        if (!collect()) return false;
        auto selected = std::ranges::find_if(tokens_, [&](const Token& token) {
            const auto& loc = token.location;
            return loc.path == query_.file && loc.range.start <= query_.at && query_.at <= loc.range.end;
        });
        if (selected == tokens_.end()) return fail("Select a Slang identifier");
        if (!lookup()) return false;
        for (auto& token : tokens_) {
            if (token.declaration && !token.definition && !token.ambiguous) token.definition = &token;
            if (token.declaration && token.definition != &token) token.ambiguous = true;
            if (rename && (token.ambiguous || !token.definition))
                return fail("Rename cancelled: an occurrence has no unique Slang definition");
        }
        auto* declaration = selected->definition;
        if (!declaration || declaration->ambiguous || selected->ambiguous)
            return fail("Cannot verify Slang declaration");
        std::error_code ec;
        for (const auto& [path, shader] : files_) {
            if (!live()) return false;
            if (shader.stamp != fileStamp(path, ec) || ec) return fail("Shader changed during search");
        }
        for (const auto& token : tokens_) {
            if (token.definition != declaration || token.ambiguous) continue;
            const auto& loc = token.location;
            if (rename) {
                if (files_.at(loc.path).collision)
                    return fail("New Slang identifier already occurs in an affected file");
                reply.edits.push_back({loc.path, loc.range, query_.replacement});
            } else
                reply.targets.push_back(loc);
        }
        return true;
    }

  public:
    Search(Request& query, std::stop_token stop) : query_(query), stop_(stop) {}
    Reply run() {
        Reply reply;
        reply.action = query_.replacement.empty() ? LspAction::References : LspAction::Rename;
        if (!search(reply)) {
            reply.edits.clear();
            reply.error = std::move(error_);
        }
        return reply;
    }
};
}

struct SlangReferences::State {
    using Task = std::packaged_task<Reply()>;
    std::mutex mutex;
    std::condition_variable_any wake;
    std::stop_source cancel;
    Task pending;
    std::future<Reply> result;
    std::jthread worker{[this](std::stop_token stop) {
        std::unique_lock lock(mutex);
        while (wake.wait(lock, stop, [&] { return pending.valid(); })) {
            auto task = std::move(pending);
            lock.unlock();
            task();
            task = {};
            lock.lock();
        }
    }};
};

SlangReferences::SlangReferences() = default;
SlangReferences::~SlangReferences() {
    cancel();
}
void SlangReferences::start(const Path& root, const Path& build, const Path& file, LspPosition at, std::string symbol,
                            std::string replacement, std::vector<Draft> drafts) {
    cancel();
    if (!state_) state_ = std::make_unique<State>();
    state_->cancel = {};
    Request query{root,
                  build,
                  (root / file).lexically_normal(),
                  at,
                  std::move(symbol),
                  std::move(replacement),
                  std::move(drafts)};
    State::Task task([query = std::move(query), stop = state_->cancel.get_token()]() mutable {
        return Search(query, stop).run();
    });
    state_->result = task.get_future();
    std::lock_guard lock(state_->mutex);
    state_->pending = std::move(task);
    state_->wake.notify_one();
}
void SlangReferences::cancel() {
    if (!state_) return;
    state_->cancel.request_stop();
    state_->result = {};
}
bool SlangReferences::busy() const {
    return state_ && state_->result.valid();
}
std::optional<Reply> SlangReferences::poll() {
    if (!busy() || state_->result.wait_for(0s) != std::future_status::ready) return {};
    return state_->result.get();
}
}
