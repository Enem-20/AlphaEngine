#include "LspClient.hpp"
#include "LspProtocol.hpp"
#include "LspTransport.hpp"
#include <array>
#include <chrono>

namespace Editor {
using namespace Lsp;
namespace {
using Clock = std::chrono::steady_clock;
constexpr std::array methods{"completion", "hover", "signatureHelp", "definition", "references", "rename"};
const char* languageId(LspLanguage language) {
    if (language == LspLanguage::Cpp) return "cpp";
    return language == LspLanguage::Lua ? "lua" : "slang";
}
}

struct LspClient::State {
    LspTransport process;
    LspLanguage language;
    Path root, build, active;
    std::string name, status;
    std::string completionPrefix;
    std::optional<LspPosition> deferredCompletion;
    Clock::time_point firstParseUntil{};
    Codec json;
    Object settings;
    Versions versions;
    std::map<Path, LspPosition> ends;
    std::vector<LspIssue> diagnostics;
    std::array<int, methods.size()> pending{};
    int serial = 1;
    unsigned version{};
    bool initialized{}, failed{}, saveText{}, saves{}, incremental{};
    bool indexing{};
    Clock::time_point deadline{};

    void fail(std::string message) {
        const bool starting = !initialized;
        process.stop();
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
        pending.fill(0);
        diagnostics.clear();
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
        if (!process.start(server.executable, server.arguments, root, server.launch, server.prepare))
            return fail(server.executable.empty() ? "not installed" : "cannot start");
        auto params = initialize(root);
        if (language == LspLanguage::Lua) params["initializationOptions"] = Object{{"workspaceTrusted", false}};
        if (language == LspLanguage::Cpp)
            params["capabilities"].getIf<Object>()->emplace("window", Object{{"workDoneProgress", true}});
        send({{"id", 1}, {"method", "initialize"}, {"params", std::move(params)}});
    }
    void serverRequest(const Value& id, std::string_view method, const Value& params) {
        Value value;
        if (method == "workspace/configuration")
            value = configuration(field(params, "items"), settings);
        else if (method == "workspace/workspaceFolders")
            value = initialize(root).at("workspaceFolders");
        else if (method == "workspace/applyEdit")
            value = Object{{"applied", false}};
        else if (method != "client/registerCapability" && method != "client/unregisterCapability" &&
                 method != "window/workDoneProgress/create" && method != "window/showMessageRequest") {
            send({{"id", id}, {"error", Object{{"code", -32601}, {"message", "Unsupported request"}}}});
            return;
        }
        send({{"id", id}, {"result", std::move(value)}});
    }
    std::optional<Reply> receive(const Value& msg) {
        const auto& params = field(msg, "params");
        auto method = str(field(msg, "method"));
        if (!method.empty()) {
            if (auto id = msg.find("id"))
                serverRequest(*id, method, params);
            else if (method == "$/progress" && str(field(params, "token")) == "backgroundIndexProgress") {
                indexing = str(field(field(params, "value"), "kind")) != "end";
                status = indexing ? name + " / indexing" : name;
            } else if (method == "textDocument/publishDiagnostics" && !active.empty() &&
                       Lsp::path(str(field(params, "uri"))) == active) {
                int stamp = number(field(params, "version"));
                if (stamp < 0 || stamp == int(versions.at(active))) {
                    firstParseUntil = {};
                    diagnostics = issues(field(params, "diagnostics"));
                }
            }
            return {};
        }
        int id = number(field(msg, "id"));
        const auto& result = field(msg, "result");
        auto error = str(field(field(msg, "error"), "message"));
        if (id == 1 && !initialized) {
            const auto& caps = field(result, "capabilities");
            if (!caps.getIf<Object>()) {
                fail(error.empty() ? "initialization failed" : std::string(error));
                return {};
            }
            auto encoding = str(field(caps, "positionEncoding"));
            if (!encoding.empty() && encoding != "utf-16") {
                fail("UTF-16 required");
                return {};
            }
            const auto& sync = field(caps, "textDocumentSync");
            incremental = number(sync) == 2 || number(field(sync, "change")) == 2;
            const auto& save = field(sync, "save");
            saves = save.getIf<Object>() || save == Value(true);
            saveText = field(save, "includeText") == Value(true);
            initialized = true;
            status = name;
            notify("initialized", {});
            return {};
        }
        auto it = std::ranges::find(pending, id);
        if (id <= 1 || it == pending.end()) return {};
        *it = 0;
        Reply reply;
        reply.action = LspAction(it - pending.begin());
        if (msg.find("error"))
            reply.error = error.empty() ? "Request failed" : std::string(error);
        else
            switch (reply.action) {
            case LspAction::Completion:
                reply.choices = completions(result, completionPrefix);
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
            }
        return reply;
    }
};

LspClient::LspClient() = default;
LspClient::~LspClient() = default;
bool LspClient::ready() const {
    return state_ && state_->initialized;
}
bool LspClient::failed() const {
    return state_ && state_->failed;
}
bool LspClient::indexing() const {
    return state_ && state_->indexing;
}
std::string_view LspClient::status() const {
    return state_ ? std::string_view(state_->status) : std::string_view{};
}
const std::vector<LspIssue>& LspClient::diagnostics() const {
    static const std::vector<LspIssue> empty;
    return state_ ? state_->diagnostics : empty;
}
void LspClient::stop() {
    state_.reset();
}
void LspClient::start(LspLanguage language, const Path& root, const Path& build) {
    if (language == LspLanguage::None) return stop();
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
    if (!ready()) return;
    auto& s = *state_;
    std::erase_if(s.versions, [&](const auto& item) {
        if (std::ranges::contains(files, item.first)) return false;
        if (item.first == s.active) {
            invalidate();
            s.active.clear();
        }
        s.ends.erase(item.first);
        s.notify("textDocument/didClose", {{"textDocument", Object{{"uri", uri(item.first)}}}});
        return true;
    });
}
void LspClient::sync(const Path& file, std::string_view text, bool active, bool saved) {
    if (!ready()) return;
    auto& s = *state_;
    if (active) {
        invalidate();
        if (s.active != file) s.firstParseUntil = {};
        s.active = file;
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
        Object change{{"text", text}};
        if (s.incremental) change["range"] = Object{{"start", position({})}, {"end", position(s.ends.at(file))}};
        s.notify("textDocument/didChange",
                 {{"textDocument", std::move(doc)}, {"contentChanges", Array{std::move(change)}}});
    }
    if (s.incremental) s.ends[file] = lspPosition(text, text.size());
    if (saved && s.saves) {
        Object params{{"textDocument", Object{{"uri", uri(file)}}}};
        if (s.saveText) params["text"] = text;
        s.notify("textDocument/didSave", std::move(params));
    }
}
void LspClient::cancel(LspAction action) {
    if (!ready()) return;
    auto& s = *state_;
    if (action == LspAction::Completion) s.deferredCompletion.reset();
    auto& id = s.pending[unsigned(action)];
    if (id) s.notify("$/cancelRequest", {{"id", id}});
    id = 0;
}
void LspClient::invalidate() {
    if (!state_) return;
    for (unsigned i = 0; i < methods.size(); ++i) cancel(LspAction(i));
    state_->diagnostics.clear();
}
void LspClient::request(LspAction action, LspPosition at, std::string name) {
    if (!ready() || state_->active.empty()) return;
    cancel(action);
    auto& s = *state_;
    if (action == LspAction::Completion && Clock::now() < s.firstParseUntil) {
        s.deferredCompletion = at;
        s.completionPrefix = std::move(name);
        return;
    }
    Object params{{"textDocument", Object{{"uri", uri(s.active)}}}, {"position", position(at)}};
    if (action == LspAction::References) params["context"] = Object{{"includeDeclaration", true}};
    if (action == LspAction::Rename) params["newName"] = std::move(name);
    if (action == LspAction::Completion) {
        s.completionPrefix = std::move(name);
        params["context"] = Object{{"triggerKind", 1}};
    }
    auto i = unsigned(action);
    s.pending[i] = ++s.serial;
    s.send({{"id", s.serial}, {"method", std::string("textDocument/") + methods[i]}, {"params", std::move(params)}});
}
std::optional<LspClient::Reply> LspClient::poll() {
    if (!state_ || state_->failed) return {};
    auto& s = *state_;
    std::string packet;
    std::size_t bytes{};
    for (int i = 0; i < 8 && bytes < 256 * 1024 && s.process.poll(packet); ++i) {
        bytes += packet.size();
        auto message = s.json.parse(packet);
        if (!message) {
            s.fail("invalid JSON");
            return {};
        }
        if (auto reply = s.receive(*message)) return reply;
    }
    if (!s.failed && !s.process.running())
        s.fail("server exited");
    else if (!s.initialized && !s.failed && Clock::now() >= s.deadline)
        s.fail("connection timed out");
    else if (s.deferredCompletion && Clock::now() >= s.firstParseUntil)
        request(LspAction::Completion, *s.deferredCompletion, std::move(s.completionPrefix));
    return {};
}
}
