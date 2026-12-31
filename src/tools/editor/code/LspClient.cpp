#include "LspClient.hpp"
#include "CppIndex.hpp"
#include "LspProtocol.hpp"
#include "LspSemantic.hpp"
#include "LspTransport.hpp"
#include <array>
#include <chrono>
#include <deque>
#include <mutex>
#include <utility>
#include <variant>

namespace Editor {
using namespace Lsp;
namespace {
using Clock = std::chrono::steady_clock;
constexpr std::array methods{"completion", "hover", "signatureHelp", "definition", "references", "rename",
                             "semanticTokens/full", "codeAction", "formatting", "inlayHint"};
constexpr bool modifies(LspAction action) {
    return action == LspAction::Rename || action == LspAction::QuickFix || action == LspAction::Format;
}
const char* languageId(LspLanguage language) {
    if (language == LspLanguage::Cpp) return "cpp";
    return language == LspLanguage::Lua ? "lua" : "slang";
}

struct Providers {
    bool quickFix{}, formatting{}, inlay{};
};
struct Handshake {
    Providers providers;
    bool incremental{}, saves{}, saveText{};
    bool semantic{}, full{};
    std::string error;
};
struct Diagnostics {
    std::filesystem::path file;
    int stamp;
    std::vector<LspIssue> entries;
};
struct Answer {
    int id;
    LspClient::Reply reply;
    std::vector<SemanticToken> tokens{};
};
struct Refresh { bool hints{}; };
using Event = std::variant<std::monostate, Handshake, Diagnostics, Answer, bool, std::string, Refresh>;

class Inbox {
    struct Packet {
        std::size_t bytes;
        Event event;
    };
    std::deque<Packet> ready_;
    std::size_t bytes_{};
    std::array<int, methods.size()> pending_{};
    std::string prefix_;
    std::string source_;
    std::map<LspAction, Versions> versions_;
    std::mutex lock_;

  public:
    bool push(std::size_t bytes, Event event) {
        std::lock_guard guard(lock_);
        if (auto* answer = std::get_if<Answer>(&event))
            if (pending_[unsigned(answer->reply.action)] != answer->id) return true;
        if (ready_.size() >= LspTransport::maxMessages || bytes > LspTransport::maxQueued - bytes_)
            return false;
        bytes_ += bytes;
        ready_.push_back({bytes, std::move(event)});
        return true;
    }
    void reset() {
        ready_.clear();
        bytes_ = 0;
        pending_.fill(0);
        versions_.clear();
        prefix_.clear();
        source_.clear();
    }
    void expect(int id, LspAction action, const std::string& prefix, const Versions& versions) {
        std::lock_guard guard(lock_);
        pending_[unsigned(action)] = id;
        if (action == LspAction::Completion) prefix_ = prefix;
        if (modifies(action)) versions_[action] = versions;
    }
    void expectSemantic(int id, std::string source) {
        std::lock_guard guard(lock_);
        pending_[unsigned(LspAction::Semantic)] = id;
        source_ = std::move(source);
    }
    std::string takeSource(int id) {
        std::lock_guard guard(lock_);
        if (pending_[unsigned(LspAction::Semantic)] != id) return {};
        return std::move(source_);
    }
    int cancel(LspAction action) {
        std::lock_guard guard(lock_);
        if (action == LspAction::Semantic) source_.clear();
        if (modifies(action)) versions_.erase(action);
        return std::exchange(pending_[unsigned(action)], 0);
    }
    auto cancelAll() {
        std::lock_guard guard(lock_);
        source_.clear();
        versions_.clear();
        return std::exchange(pending_, {});
    }
    bool accept(Answer& answer, const Versions& versions) {
        std::lock_guard guard(lock_);
        auto& id = pending_[unsigned(answer.reply.action)];
        if (id != answer.id) return false;
        id = 0;
        if (answer.reply.action == LspAction::Semantic) source_.clear();
        if (modifies(answer.reply.action)) {
            auto expected = versions_.extract(answer.reply.action);
            if (!expected || versions != expected.mapped()) {
                answer.reply.edits.clear();
                answer.reply.fixes.clear();
                answer.reply.error = "Documents changed during request";
            }
        }
        return true;
    }
    std::optional<Event> pop() {
        std::lock_guard guard(lock_);
        if (ready_.empty()) return {};
        auto packet = std::move(ready_.front());
        ready_.pop_front();
        bytes_ -= packet.bytes;
        return std::move(packet.event);
    }
    int pending(LspAction action) {
        std::lock_guard guard(lock_);
        return pending_[unsigned(action)];
    }
    bool match(int id, LspAction& action, std::string& prefix, Versions& versions) {
        std::lock_guard guard(lock_);
        auto it = std::ranges::find(pending_, id);
        if (it == pending_.end()) return false;
        action = LspAction(it - pending_.begin());
        if (action == LspAction::Completion) prefix = prefix_;
        if (modifies(action)) versions = versions_.at(action);
        return true;
    }
    bool empty() {
        std::lock_guard guard(lock_);
        return ready_.empty();
    }
};

struct Decoder {
    Inbox& inbox;
    const std::filesystem::path& root;
    const Object& settings;
    std::optional<SemanticLegend> legend{};

    Object serverRequest(const Value& id, std::string_view method, const Value& params) const {
        Value value;
        if (method == "workspace/configuration")
            value = configuration(field(params, "items"), settings);
        else if (method == "workspace/workspaceFolders")
            value = initialize(root).at("workspaceFolders");
        else if (method == "workspace/applyEdit")
            value = Object{{"applied", false}};
        else if (method != "workspace/semanticTokens/refresh" && method != "workspace/inlayHint/refresh" &&
                 method != "client/registerCapability" && method != "client/unregisterCapability" &&
                 method != "window/workDoneProgress/create" && method != "window/showMessageRequest")
            return {{"id", id}, {"error", Object{{"code", -32601}, {"message", "Unsupported request"}}}};
        return {{"id", id}, {"result", std::move(value)}};
    }
    Handshake handshake(const Value& result, std::string_view error) {
        Handshake hello;
        const auto& caps = field(result, "capabilities");
        auto encoding = str(field(caps, "positionEncoding"));
        if (!caps.getIf<Object>())
            hello.error = error.empty() ? "initialization failed" : std::string(error);
        else if (!encoding.empty() && encoding != "utf-16")
            hello.error = "UTF-16 required";
        const auto& sync = field(caps, "textDocumentSync");
        hello.incremental = number(sync) == 2 || number(field(sync, "change")) == 2;
        const auto& save = field(sync, "save");
        hello.saves = save.getIf<Object>() || save == Value(true);
        hello.saveText = field(save, "includeText") == Value(true);
        legend = SemanticLegend::parse(field(caps, "semanticTokensProvider"));
        hello.semantic = legend.has_value();
        hello.full = legend && legend->full();
        auto provides = [&](std::string_view key) {
            const auto& setting = field(caps, key);
            return setting.getIf<Object>() || setting == Value(true);
        };
        hello.providers = {provides("codeActionProvider"), provides("documentFormattingProvider"),
                           provides("inlayHintProvider")};
        return hello;
    }

    bool operator()(std::string_view packet) {
        const auto bytes = packet.size();
        if (legend) {
            if (auto result = SemanticPacket::parse(packet)) {
                auto source = inbox.takeSource(result->id);
                if (source.empty()) return true;
                Answer answer{result->id, {}};
                answer.reply.action = LspAction::Semantic;
                answer.tokens = legend->decode(source, result->data);
                return inbox.push(bytes, std::move(answer));
            }
        }
        if (bytes >= 64 * 1024) {
            for (auto action : {LspAction::References, LspAction::Definition}) {
                int id = inbox.pending(action);
                if (auto targets = locationBatches(packet, id)) {
                    LspClient::Reply reply;
                    reply.action = action;
                    reply.targets = std::move(*targets);
                    return inbox.push(bytes, Answer{id, std::move(reply)});
                }
            }
        }
        auto message = Codec{}.parse(packet);
        if (!message) return inbox.push(bytes, std::monostate{});
        const auto& msg = *message;
        const auto& params = field(msg, "params");
        auto method = str(field(msg, "method"));
        if (!method.empty()) {
            if (method == "workspace/semanticTokens/refresh" && !inbox.push(0, Refresh{})) return false;
            if (method == "workspace/inlayHint/refresh" && !inbox.push(0, Refresh{true})) return false;
            if (auto id = msg.find("id")) {
                auto response = serverRequest(*id, method, params);
                response.emplace("jsonrpc", "2.0");
                auto data = Codec{}.serialize(std::move(response));
                if (!data) return false;
                auto size = data->size();
                return inbox.push(size, std::move(*data));
            }
            if (method == "$/progress" && str(field(params, "token")) == "backgroundIndexProgress")
                return inbox.push(bytes, str(field(field(params, "value"), "kind")) != "end");
            if (method == "textDocument/publishDiagnostics")
                return inbox.push(bytes, Diagnostics{Lsp::path(str(field(params, "uri"))),
                                                     number(field(params, "version")),
                                                     issues(field(params, "diagnostics"))});
            return true;
        }
        int id = number(field(msg, "id"));
        const auto& result = field(msg, "result");
        auto error = str(field(field(msg, "error"), "message"));
        if (id == 1) return inbox.push(bytes, handshake(result, error));
        if (id <= 1) return true;
        LspClient::Reply reply;
        std::string prefix;
        Versions versions;
        if (!inbox.match(id, reply.action, prefix, versions)) return true;
        if (msg.find("error"))
            reply.error = error.empty() ? "Request failed" : std::string(error);
        else
            switch (reply.action) {
            case LspAction::Completion:
                reply.choices = completions(result, prefix);
                break;
            case LspAction::Hover:
            case LspAction::Signature:
                reply.help = help(result, reply.action == LspAction::Signature);
                break;
            case LspAction::References:
            case LspAction::Definition:
                reply.targets = locations(result);
                break;
            case LspAction::Rename:
                reply.edits = edits(result, versions);
                break;
            case LspAction::QuickFix:
                reply.fixes = fixes(result, versions);
                break;
            case LspAction::Format:
                reply.edits = formatting(result);
                if (reply.edits.empty() && !list(result).empty()) reply.error = "Invalid formatting edits";
                break;
            case LspAction::Inlay:
                reply.hints = typeHints(result);
                break;
            case LspAction::Semantic:
                break;
            }
        return inbox.push(bytes, Answer{id, std::move(reply)});
    }
};
}

struct LspClient::State {
    LspLanguage language;
    Providers providers;
    Path root, build, active;
    std::string name, status;
    std::string completionPrefix;
    std::optional<LspPosition> deferredCompletion, deferredFix;
    Clock::time_point firstParseUntil{};
    Codec json;
    Object settings;
    Versions versions;
    std::map<Path, std::string> previous;
    std::vector<LspIssue> diagnostics;
    std::optional<std::vector<SemanticToken>> tokens;
    Clock::time_point highlightAt{Clock::time_point::max()};
    bool semantic{}, full{};
    int serial = 1;
    unsigned version{};
    bool initialized{}, failed{}, saveText{}, saves{}, incremental{};
    bool indexing{};
    bool refreshHints{};
    Clock::time_point deadline{};
    Inbox inbox;
    LspTransport process;

    void fail(std::string message) {
        const bool starting = !initialized;
        process.stop();
        inbox.reset();
        if (starting && process.optimized()) {
            // No document has been sent yet. Retry this handshake once with the original environment.
            auto server = lspServer(language, build);
            server.launch = LspLaunch::Default;
            connect(server);
            return;
        }
        initialized = false;
        failed = true;
        status = name + " / " + message;
        diagnostics.clear();
        tokens.reset();
    }
    void send(Object data) {
        if (failed) return;
        data.emplace("jsonrpc", "2.0");
        auto encoded = json.serialize(std::move(data));
        if (!encoded || !process.send(std::move(*encoded))) fail("connection lost");
    }
    void notify(const char* method, Object params) { send({{"method", method}, {"params", std::move(params)}}); }
    void connect(const LspServer& server) {
        name = server.name;
        status = name + "...";
        deadline = Clock::now() + std::chrono::seconds(20);
        if (!process.start(server.executable, server.arguments, root, server.launch, server.prepare,
                           Decoder{inbox, root, settings}))
            return fail(server.executable.empty() ? "not installed" : "cannot start");
        auto params = initialize(root);
        if (language == LspLanguage::Lua) params["initializationOptions"] = Object{{"workspaceTrusted", false}};
        if (language == LspLanguage::Cpp)
            params["capabilities"].getIf<Object>()->emplace("window", Object{{"workDoneProgress", true}});
        send({{"id", 1}, {"method", "initialize"}, {"params", std::move(params)}});
    }
    std::optional<Reply> receive(Event event) {
        if (auto* hello = std::get_if<Handshake>(&event)) {
            if (initialized) return {};
            if (!hello->error.empty()) {
                fail(std::move(hello->error));
                return {};
            }
            incremental = hello->incremental;
            providers = hello->providers;
            saves = hello->saves;
            saveText = hello->saveText;
            semantic = hello->semantic;
            full = hello->full;
            initialized = true;
            status = name;
            notify("initialized", {});
        } else if (auto* report = std::get_if<Diagnostics>(&event)) {
            if (!active.empty() && report->file == active &&
                (report->stamp < 0 || report->stamp == int(versions.at(active)))) {
                firstParseUntil = {};
                diagnostics = std::move(report->entries);
            }
        } else if (auto* progress = std::get_if<bool>(&event)) {
            indexing = *progress;
            status = indexing ? name + " / indexing" : name;
        } else if (auto* response = std::get_if<std::string>(&event)) {
            if (!process.send(std::move(*response))) fail("connection lost");
        } else if (auto* answer = std::get_if<Answer>(&event)) {
            if (!inbox.accept(*answer, versions)) return {};
            if (answer->reply.action == LspAction::Format)
                for (auto& edit : answer->reply.edits) edit.path = active;
            if (answer->reply.action != LspAction::Semantic) return std::move(answer->reply);
            tokens = std::move(answer->tokens);
        } else if (auto* refresh = std::get_if<Refresh>(&event)) {
            if (refresh->hints) refreshHints = true;
            else if (semantic && !active.empty()) highlightAt = Clock::now() + std::chrono::milliseconds(200);
        } else {
            fail("invalid JSON");
        }
        return {};
    }
};

LspClient::LspClient() = default;
LspClient::~LspClient() = default;
bool LspClient::ready() const {
    return local_ || (state_ && state_->initialized);
}
bool LspClient::failed() const {
    return state_ && state_->failed;
}
bool LspClient::indexing() const {
    return state_ && state_->indexing;
}
std::string_view LspClient::status() const {
    if (local_) return local_->status();
    return state_ ? std::string_view(state_->status) : std::string_view{};
}
const std::vector<LspIssue>& LspClient::diagnostics() const {
    if (local_) return local_->diagnostics();
    static const std::vector<LspIssue> empty;
    return state_ ? state_->diagnostics : empty;
}
void LspClient::stop() {
    local_.reset();
    state_.reset();
}
void LspClient::start(LspLanguage language, const Path& root, const Path& build) {
    if (language == LspLanguage::None) return stop();
    if (language == LspLanguage::Cpp && builtinCpp()) {
        if (local_ && local_->matches(root)) return;
        stop();
        local_ = std::make_unique<CppIndex>(root);
        return;
    }
    if (state_ && state_->language == language && state_->root == root && state_->build == build) return;
    stop();
    auto server = lspServer(language, build);
    auto& s = *(state_ = std::make_unique<State>());
    s.language = language;
    s.root = root;
    s.build = build;
    s.settings = lspSettings(language, root, build);
    s.connect(server);
}
void LspClient::retain(const std::vector<Path>& files) {
    if (local_) return local_->retain(files);
    if (!ready()) return;
    auto& s = *state_;
    std::erase_if(s.versions, [&](const auto& item) {
        if (std::ranges::contains(files, item.first)) return false;
        if (item.first == s.active) {
            invalidate();
            s.active.clear();
        }
        s.previous.erase(item.first);
        s.notify("textDocument/didClose", {{"textDocument", Object{{"uri", uri(item.first)}}}});
        return true;
    });
}
void LspClient::sync(const Path& file, std::string_view text, bool active, bool saved) {
    if (local_) return local_->sync(file, text, active);
    if (!ready()) return;
    auto& s = *state_;
    if (active || file == s.active) {
        invalidate();
        if (s.active != file) s.firstParseUntil = {};
        s.active = file;
        if (s.semantic) s.highlightAt = Clock::now() + std::chrono::milliseconds(120);
    }
    auto [entry, first] = s.versions.insert_or_assign(file, ++s.version);
    Object doc{{"uri", uri(file)}, {"version", entry->second}};
    if (first) {
        // Before the first parse clangd may return an untyped word list even for member access.
        // Bound the wait for servers that do not publish diagnostics.
        if (active && s.language == LspLanguage::Cpp)
            s.firstParseUntil = Clock::now() + std::chrono::seconds(2);
        doc["text"] = text;
        doc["languageId"] = languageId(s.language);
        s.notify("textDocument/didOpen", {{"textDocument", std::move(doc)}});
    } else {
        auto edit = s.incremental ? Lsp::change(s.previous.at(file), text) : Object{{"text", text}};
        s.notify("textDocument/didChange",
                 {{"textDocument", std::move(doc)}, {"contentChanges", Array{std::move(edit)}}});
    }
    if (s.incremental) s.previous[file] = text;
    if (saved && s.saves) {
        Object params{{"textDocument", Object{{"uri", uri(file)}}}};
        if (s.saveText) params["text"] = text;
        s.notify("textDocument/didSave", std::move(params));
    }
}
void LspClient::cancel(LspAction action) {
    if (local_) return local_->cancel(action);
    if (!ready()) return;
    auto& s = *state_;
    if (action == LspAction::Completion) s.deferredCompletion.reset();
    if (action == LspAction::QuickFix) s.deferredFix.reset();
    auto id = s.inbox.cancel(action);
    if (id) s.notify("$/cancelRequest", {{"id", id}});
}
void LspClient::invalidate() {
    if (local_) return local_->invalidate();
    if (!state_) return;
    if (ready()) {
        state_->deferredCompletion.reset();
        state_->deferredFix.reset();
        for (int id : state_->inbox.cancelAll())
            if (id) state_->notify("$/cancelRequest", {{"id", id}});
    }
    state_->diagnostics.clear();
    state_->tokens.reset();
    state_->highlightAt = Clock::time_point::max();
}
bool LspClient::takeHintRefresh() {
    return state_ && ready() && std::exchange(state_->refreshHints, false);
}
bool LspClient::supports(LspAction action) const {
    if (local_) return local_->supports(action);
    if (!ready()) return false;
    if (action == LspAction::QuickFix) return state_->providers.quickFix;
    if (action == LspAction::Format) return state_->providers.formatting;
    if (action == LspAction::Inlay) return state_->providers.inlay;
    if (action == LspAction::Semantic) return state_->semantic;
    return true;
}
void LspClient::request(LspAction action, LspPosition at, std::string name, LspPosition end) {
    if (local_) return local_->request(action, at, std::move(name));
    if (!ready() || state_->active.empty() || action == LspAction::Semantic) return;
    cancel(action);
    auto& s = *state_;
    if (action == LspAction::Completion && Clock::now() < s.firstParseUntil) {
        s.deferredCompletion = at;
        s.completionPrefix = std::move(name);
        return;
    }
    if (action == LspAction::QuickFix && Clock::now() < s.firstParseUntil) {
        s.deferredFix = at;
        return;
    }
    Object params{{"textDocument", Object{{"uri", uri(s.active)}}}};
    if (action == LspAction::QuickFix) params.merge(fixContext(at, s.diagnostics));
    else if (action == LspAction::Format)
        params["options"] = Object{{"tabSize", 4}, {"insertSpaces", true}};
    else if (action == LspAction::Inlay)
        params["range"] = Object{{"start", position(at)}, {"end", position(end)}};
    else params["position"] = position(at);
    if (action == LspAction::References) params["context"] = Object{{"includeDeclaration", true}};
    if (action == LspAction::Rename) params["newName"] = std::move(name);
    if (action == LspAction::Completion) {
        s.completionPrefix = std::move(name);
        params["context"] = Object{{"triggerKind", 1}};
    }
    auto i = unsigned(action);
    s.inbox.expect(++s.serial, action, s.completionPrefix, s.versions);
    s.send({{"id", s.serial}, {"method", std::string("textDocument/") + methods[i]}, {"params", std::move(params)}});
}
void LspClient::highlight(std::string_view text) {
    if (!state_ || !ready() || Clock::now() < state_->highlightAt) return;
    auto& s = *state_;
    s.highlightAt = Clock::time_point::max();
    if (text.empty() || text.size() > SemanticLegend::maxSource || s.active.empty()) return;
    cancel(LspAction::Semantic);
    Object params{{"textDocument", Object{{"uri", uri(s.active)}}}};
    if (!s.full)
        params["range"] = Object{{"start", position({})}, {"end", position(lspPosition(text, text.size()))}};
    s.inbox.expectSemantic(++s.serial, std::string(text));
    s.send({{"id", s.serial},
            {"method", s.full ? "textDocument/semanticTokens/full" : "textDocument/semanticTokens/range"},
            {"params", std::move(params)}});
}
std::optional<std::vector<SemanticToken>> LspClient::takeSemantics() {
    if (local_) return local_->takeSemantics();
    if (!state_) return {};
    return std::exchange(state_->tokens, {});
}
std::optional<LspClient::Reply> LspClient::poll() {
    if (local_) return local_->poll();
    if (!state_ || state_->failed) return {};
    auto& s = *state_;
    for (int i = 0; i < 8; ++i) {
        auto event = s.inbox.pop();
        if (!event) break;
        if (auto reply = s.receive(std::move(*event))) return reply;
    }
    if (!s.failed && !s.process.running() && s.inbox.empty()) {
        auto reason = s.process.error();
        s.fail(reason.empty() ? "server exited" : std::move(reason));
    } else if (!s.initialized && !s.failed && Clock::now() >= s.deadline)
        s.fail("connection timed out");
    else if (s.deferredCompletion && Clock::now() >= s.firstParseUntil)
        request(LspAction::Completion, *s.deferredCompletion, std::move(s.completionPrefix));
    else if (s.deferredFix && Clock::now() >= s.firstParseUntil)
        request(LspAction::QuickFix, *s.deferredFix);
    return {};
}
}
