#pragma once
#include "CodeCall.hpp"
#include "CodeInlays.hpp"
#include "DocumentSession.hpp"
#include "EditorProject.hpp"
#include "LspClient.hpp"
#include "LspHighlights.hpp"
#include "ReflectionCheck.hpp"
#include "SlangReferences.hpp"
#include <chrono>
#include <cstdlib>

namespace Editor {
class CodeServices {
    using Clock = std::chrono::steady_clock;
    using Path = std::filesystem::path;
    using Action = LspAction;
    static constexpr std::size_t limit = 1024 * 1024;
    static constexpr auto never = Clock::time_point::max();

    LspClient client_;
    LspHighlights highlights_;
    CodeInlays inlays_;
    ReflectionCheck checker_;
    SlangReferences slang_;
    Path file_;
    LspLanguage language_{};
    enum class Mode { Auto, On, Off };
    Mode mode_{[] {
        const auto value = std::getenv("ALPHA_EDITOR_LSP");
        if (value && std::string_view(value) == "0") return Mode::Off;
        if (value && std::string_view(value) == "1") return Mode::On;
        return Mode::Auto;
    }()};
    bool requested_{};
    bool localCpp_{};
    unsigned head_{}, saved_{}, generation_{};
    std::uint64_t drafts_{};
    bool background_{}, saving_{}, reflection_{}, compiling_{}, large_{};
    Clock::time_point syncAt_{never}, checkAt_{never}, hoverAt_{never}, pollAt_{};
    Clock::time_point projectReady_{}, detectAt_{never};
    std::size_t cursor_{}, hovered_{std::string::npos}, hoverEnd_{};
    std::string hover_, compilerError_;
    CodeCall call_;
    std::vector<LspIssue> checked_;
    struct Query {
        Action action;
        std::size_t cursor;
        unsigned head;
        std::string name;
        bool debounce{};
    };
    std::optional<Query> query_;
    bool interactive_{};
    Clock::time_point expire_{never};

    void synchronize(const DocumentSession& session) {
        auto& d = session.current();
        if (background_) {
            std::vector<Path> paths{file_};
            session.eachDraft([&](const CodeDocument& doc) {
                if (lspLanguage(doc.path) != language_ || doc.text.size() > limit) return;
                paths.push_back(doc.path);
                client_.sync(doc.path, doc.text, false);
            });
            client_.retain(paths);
        }
        client_.sync(file_, d.text, true, saving_);
        background_ = saving_ = false;
        syncAt_ = never;
    }
    void changed(const DocumentSession& session, Clock::time_point now) {
        const auto& d = session.current();
        const bool switched = file_ != d.path;
        if (switched) {
            file_ = d.path;
            language_ = d.readOnly && !file_.has_extension() ? LspLanguage::Cpp : lspLanguage(file_);
            localCpp_ = language_ == LspLanguage::Cpp && builtinCpp();
        }
        large_ = d.text.size() > limit;
        background_ |= switched || drafts_ != session.draftsRevision();
        drafts_ = session.draftsRevision();
        saving_ = !switched && d.history().saved() != saved_ && d.history().saved() == d.history().head();
        if (switched || large_ || !client_.ready()) highlights_.clear();
        else if (head_ != d.history().head()) highlights_.retain(d.text, d.lastEdit());
        else if (!saving_) highlights_.clear();
        saved_ = d.history().saved();
        head_ = d.history().head();
        cursor_ = d.cursor;
        ++generation_;
        client_.invalidate();
        inlays_.clear();
        checker_.cancel();
        slang_.cancel();
        checked_.clear();
        compilerError_.clear();
        compiling_ = false;
        if (switched || large_) call_.clear();
        else call_.update(d, true);
        hover_.clear();
        hovered_ = std::string::npos;
        hoverAt_ = never;
        if (switched || (query_ && (query_->head != head_ || query_->cursor != cursor_))) query_.reset();
        if (!query_) interactive_ = false;
        detectAt_ = checkAt_ = never;
        if (mode_ == Mode::Off || large_ || language_ == LspLanguage::None) {
            reflection_ = false;
            client_.stop();
            return;
        }
        if (enabled()) client_.start(language_, project.root, project.build);
        else if (switched) client_.stop();
        syncAt_ = switched || saving_ ? now : now + std::chrono::milliseconds(155);
        if (switched) reflection_ = false;
        // Detect C++ reflection once after a typing burst, before the ordinary server sync.
        if (language_ == LspLanguage::Cpp && !localCpp_) {
            detectAt_ = syncAt_;
            checkAt_ = now + std::chrono::milliseconds(600);
        }
        pollAt_ = now;
    }
    void dispatch(const DocumentSession& session, const Query& query) {
        const auto& d = session.current();
        auto point = lspPosition(d.text, query.cursor);
        if (language_ == LspLanguage::Slang &&
            (query.action == Action::Rename || query.action == Action::References)) {
            std::vector<SlangReferences::Draft> drafts{{file_, d.text}};
            session.eachDraft([&](const CodeDocument& doc) {
                if (lspLanguage(doc.path) == language_) drafts.emplace_back(doc.path, doc.text);
            });
            slang_.start(project.root, project.build, file_, point, symbol(d), query.name, std::move(drafts));
        } else if (query.action == Action::Completion) {
            auto start = d.cursor;
            while (start && CodeDocument::word(d.text[start - 1])) --start;
            client_.request(query.action, point, d.text.substr(start, d.cursor - start));
        } else
            client_.request(query.action, point, query.name);
    }
    void compilerResult(const CodeDocument& d, const ReflectionCheck::Result& result) {
        if (result.revision != generation_ || result.file != file_) return;
        compiling_ = false;
        compilerError_ = result.error;
        for (const auto& issue : result.issues) {
            auto line = std::clamp(int(issue.line), 1, d.lineCount()) - 1;
            auto start = d.lineStart(line);
            auto end = std::min(d.end(start), start + std::max(issue.column, 1u) - 1);
            auto p = lspPosition(std::string_view(d.text).substr(start, end - start), end - start);
            p.line = unsigned(line);
            checked_.push_back({{p, p}, issue.message, issue.warning});
        }
    }

  public:
    static std::string symbol(const CodeDocument& d) {
        auto first = d.cursor, last = first;
        auto word = [](unsigned char c) { return c >= 128 || CodeDocument::word(char(c)); };
        while (first && word(d.text[first - 1])) --first;
        while (last < d.text.size() && word(d.text[last])) ++last;
        return d.text.substr(first, last - first);
    }
    void close() {
        client_.stop();
        highlights_.clear();
        inlays_.clear();
        checker_.cancel();
        slang_.cancel();
        file_.clear();
        query_.reset();
        requested_ = false;
        interactive_ = false;
        language_ = {};
        localCpp_ = false;
        reflection_ = compiling_ = large_ = false;
        detectAt_ = checkAt_ = never;
        hover_.clear();
        call_.clear();
        checked_.clear();
    }
    bool enabled() const { return mode_ == Mode::On || requested_ || (mode_ != Mode::Off && localCpp_ && !large_); }
    bool localCpp() const { return localCpp_; }
    void observe(const DocumentSession& session) {
        auto& d = session.current();
        if (file_ != d.path || head_ != d.history().head() || saved_ != d.history().saved() ||
            drafts_ != session.draftsRevision())
            changed(session, Clock::now());
    }
    bool canNavigate() const { return mode_ != Mode::Off && !large_ && supported(); }
    bool permitsLsp() const { return mode_ != Mode::Off; }
    bool activate() {
        if (!canNavigate()) return false;
        if (!enabled() || client_.failed()) {
            if (client_.failed()) client_.stop();
            requested_ = true;
            client_.start(language_, project.root, project.build);
            background_ = true;
            syncAt_ = pollAt_ = Clock::now();
        }
        return true;
    }
    void toggle() {
        mode_ = enabled() ? Mode::Off : Mode::On;
        close();
    }
    bool supported() const { return language_ != LspLanguage::None; }
    bool waiting() const { return interactive_; }
    std::string_view status() const {
        if (mode_ == Mode::Off) return "Local";
        if (large_) return "Local / over 1 MiB";
        if (slang_.busy()) return "Finding shader references...";
        if (reflection_) {
            if (!compilerError_.empty()) return compilerError_;
            return compiling_ || checkAt_ != never ? "GCC C++26..." : "GCC C++26";
        }
        return enabled() ? client_.status() : "Local / Ctrl+Space";
    }
    const auto& issues() const { return reflection_ ? checked_ : client_.diagnostics(); }
    bool hintsEnabled() const {
        return inlays_.enabled() && enabled() && (!client_.ready() || client_.supports(Action::Inlay));
    }
    bool toggleHints() {
        const bool wasActive = enabled();
        if (!activate()) return false;
        if (client_.ready() && !client_.supports(Action::Inlay)) return false;
        if (wasActive || !inlays_.enabled()) inlays_.toggle(client_);
        return true;
    }
    auto inlays(const CodeDocument& doc, int first, int last) {
        if (enabled() && syncAt_ == never && head_ == doc.history().head() && file_ == doc.path)
            inlays_.request(client_, doc, first, last);
        return inlays_.from(first);
    }
    SemanticView semantics(const CodeDocument& d, std::size_t begin, std::size_t end) const {
        if (head_ != d.history().head() || file_ != d.path) return {};
        return highlights_.view(begin, end);
    }
    std::string_view hoverHelp() const { return hover_; }
    std::string_view signatureHelp() const { return call_.help(); }
    void request(Action action, const CodeDocument& d, std::string name = {}) {
        if (!activate()) return;
        if (action == Action::Signature) {
            if (call_.ask(d)) client_.cancel(Action::Signature);
            return;
        }
        interactive_ = action == Action::Definition || action == Action::References || action == Action::Rename ||
                       action == Action::Format || action == Action::QuickFix;
        if (interactive_) expire_ = Clock::now() + std::chrono::seconds(60);
        query_ = Query{action, d.cursor, d.history().head(), std::move(name)};
    }
    void typed(const CodeDocument& d, char c) {
        if (client_.failed() || d.text.size() > limit) return;
        if (!enabled() && (c != '(' || language_ != LspLanguage::Cpp || !canNavigate() ||
                           !CodeCall::needsServer(d))) return;
        if (c == '(' || c == ',') return request(Action::Signature, d);
        if (c == '.' || c == ':' || c == '>') return request(Action::Completion, d);
        if (CodeDocument::word(c)) {
            request(Action::Completion, d);
            if (query_) query_->debounce = true;
        }
    }
    void dismiss() {
        client_.cancel(Action::Completion);
        client_.cancel(Action::Signature);
        client_.cancel(Action::Hover);
        hoverAt_ = never;
        call_.clear();
        hover_.clear();
        query_.reset();
    }
    void cancel() {
        dismiss();
        interactive_ = false;
        client_.cancel(Action::Definition);
        client_.cancel(Action::References);
        client_.cancel(Action::Rename);
        client_.cancel(Action::Format);
        client_.cancel(Action::QuickFix);
        slang_.cancel();
    }
    void hover(std::size_t at, std::size_t end) {
        if (hovered_ == at) return;
        hovered_ = at;
        hoverEnd_ = end;
        hover_.clear();
        client_.cancel(Action::Hover);
        hoverAt_ = at == std::string::npos ? never : Clock::now() + std::chrono::milliseconds(370);
    }
    std::optional<LspClient::Reply> tick(DocumentSession& session) {
        auto& d = session.current();
        observe(session);
        if (!supported() || large_) return {};
        const auto now = Clock::now();
        if (now >= hoverAt_ && hoverEnd_) {
            hover_ = d.signature(hovered_, hoverEnd_);
            hoverEnd_ = 0;
        }
        if (now >= detectAt_) {
            detectAt_ = never;
            reflection_ = ReflectionCheck::uses(d.text);
            if (!reflection_) checkAt_ = never;
        }
        if (!enabled() && !reflection_) return {};
        if (cursor_ != d.cursor) {
            cursor_ = d.cursor;
            client_.cancel(Action::Completion);
            if (call_.update(d, false)) client_.cancel(Action::Signature);
            client_.cancel(Action::Definition);
            client_.cancel(Action::References);
            client_.cancel(Action::Rename);
            client_.cancel(Action::Format);
            client_.cancel(Action::QuickFix);
            slang_.cancel();
            if (query_ && query_->cursor != cursor_) query_.reset();
            if (!query_) interactive_ = false;
        }
        if (now >= checkAt_) {
            checkAt_ = never;
            compiling_ = true;
            checker_.request(project.build, file_, d.text, generation_);
        }
        if (now >= pollAt_) {
            pollAt_ = now + std::chrono::milliseconds(8);
            if (compiling_) {
                if (auto result = checker_.poll()) compilerResult(d, *result);
            }
            if (auto result = slang_.poll()) {
                interactive_ = false;
                return result;
            }
            auto reply = client_.poll();
            if (auto fresh = client_.takeSemantics())
                highlights_.install(std::move(*fresh), d.text.size(), d.lastEdit().sequence);
            if (client_.failed()) {
                highlights_.clear();
                inlays_.clear();
            }
            if (reply) {
                switch (reply->action) {
                case Action::Completion:
                    d.suggestions(std::move(reply->choices));
                    break;
                case Action::Hover:
                    if (!reply->help.empty()) hover_ = std::move(reply->help);
                    break;
                case Action::Signature:
                    call_.receive(std::move(reply->help));
                    break;
                case Action::Inlay:
                    inlays_.receive(d, reply->hints);
                    break;
                default:
                    interactive_ = false;
                    return reply;
                }
            }
        }
        if (client_.failed() && !interactive_) query_.reset();
        if (interactive_ && (client_.failed() || now >= expire_)) {
            LspClient::Reply failed;
            failed.error = client_.failed() ? std::string(client_.status()) : "Language request timed out";
            cancel();
            return failed;
        }
        if (!client_.ready()) return {};
        if (syncAt_ != never && now < syncAt_ && !call_.immediate() && (!query_ || query_->debounce)) return {};
        if (syncAt_ != never) {
            synchronize(session);
            // Allow clangd to announce its initial indexing job before a cross-file query.
            projectReady_ = now + std::chrono::milliseconds(350);
        }
        if (call_.dispatch()) client_.request(Action::Signature, lspPosition(d.text, d.cursor));
        if (query_) {
            if (!client_.supports(query_->action)) {
                LspClient::Reply unsupported;
                unsupported.action = query_->action;
                unsupported.error = "Language server does not support this action";
                cancel();
                return unsupported;
            }
            if (language_ == LspLanguage::Cpp && !localCpp_ &&
                (query_->action == Action::Rename || query_->action == Action::References) &&
                (now < projectReady_ || client_.indexing()))
                return {};
            dispatch(session, *query_);
            query_.reset();
        }
        if (now >= hoverAt_) {
            hoverAt_ = never;
            client_.request(Action::Hover, lspPosition(d.text, hovered_));
        }
        client_.highlight(d.text);
        return {};
    }
};
}
