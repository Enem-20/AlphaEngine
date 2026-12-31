#pragma once

#include "CodeServices.hpp"
#include "IndexedRename.hpp"
#include "LspEdits.hpp"
#include "HeaderNavigation.hpp"

namespace Editor {
class SymbolRename {
    using Clock = std::chrono::steady_clock;
    using Path = std::filesystem::path;
    using Reply = LspClient::Reply;
    struct Pending {
        Path file;
        unsigned revision{};
        std::uint64_t drafts{};
        std::size_t cursor{};
        std::string before, after;
        std::shared_ptr<const CrossIndex> index;
        IndexedRename plan;
        enum Mode { Local, Native, Cpp, Shader } mode{Local};
        Clock::time_point deadline{Clock::now() + std::chrono::seconds(60)}, ready{};
        LspClient cpp;
        SlangReferences shader;
        bool current(const DocumentSession& session) const {
            const auto& d = session.current();
            return file == d.path && d.history().head() == revision && drafts == session.draftsRevision() &&
                   cursor == d.cursor;
        }
        Status sync(DocumentSession& session) {
            const auto& path = plan.declaration->path;
            auto source = session.current().storage().read(path);
            if (!source) return fail(source.error());
            if (source->starts_with("\xef\xbb\xbf")) source->erase(0, 3);
            std::erase(*source, '\r');
            session.eachOpen([&](const OpenFile& file) {
                const auto& d = file.doc;
                if (d.path == path) *source = d.text;
                else if (lspLanguage(d.path) == LspLanguage::Cpp && d.dirty())
                    cpp.sync(d.path, d.text, false);
            });
            if (source->size() > 1024 * 1024) return fail("Declaration file exceeds 1 MiB");
            auto offset = lspOffset(*source, plan.declaration->range.start);
            if (!offset || std::string_view(*source).substr(*offset, before.size()) != before)
                return fail("Indexed declaration changed");
            cpp.sync(path, *source, true);
            ready = Clock::now() + std::chrono::milliseconds(350);
            return {};
        }
    };
    std::unique_ptr<Pending> pending_;

    static Reply result(std::string error = {}) {
        Reply reply;
        reply.action = LspAction::Rename;
        reply.error = std::move(error);
        return reply;
    }

  public:
    void cancel() { pending_.reset(); }
    bool busy() const { return bool(pending_); }
    Status start(DocumentSession& session, CodeServices& services, std::shared_ptr<const CrossIndex> index,
                 const SymbolSource::Hit* hit, std::string before, std::string after) {
        cancel();
        auto request = std::make_unique<Pending>();
        auto& r = *request;
        auto& d = session.current();
        r.file = d.path;
        r.revision = d.history().head();
        r.cursor = d.cursor;
        r.drafts = session.draftsRevision();
        r.index = std::move(index);
        r.before = std::move(before);
        r.after = std::move(after);
        if (!d.editable()) return fail(d.readOnlyReason());
        if (hit) {
            if (!r.index || hit->name != r.before) return fail("Symbol index changed");
            if (auto status = r.plan.prepare(*r.index, *hit, r.after); !status) return status;
        }
        if (!hit || (r.plan.declaration && !d.isJson() && d.lexicalColor(hit->begin) != Palette::codeString)) {
            if (!services.activate()) return fail("Enable LSP for native rename");
            if (CodeServices::symbol(d) != r.before) return fail("Rename selection changed");
            services.request(LspAction::Rename, d, r.after);
            r.mode = Pending::Native;
        } else if (auto& target = r.plan.declaration) {
            if (!services.permitsLsp()) return fail("Enable LSP to verify native references");
            if (HeaderNavigation::access(target->path) != HeaderNavigation::Access::Editable)
                return fail("Cannot edit the declaration");
            if (lspLanguage(target->path) == LspLanguage::Slang) {
                std::vector<SlangReferences::Draft> drafts;
                session.eachDraft([&](const auto& doc) {
                    if (lspLanguage(doc.path) == LspLanguage::Slang) drafts.emplace_back(doc.path, doc.text);
                });
                r.shader.start(project.root, project.build, target->path, target->range.start, r.before,
                               r.after, std::move(drafts));
                r.mode = Pending::Shader;
            } else {
                if (builtinCpp()) return fail("Verifying native references requires ALPHA_CLANGD");
                r.cpp.start(LspLanguage::Cpp, project.root, project.build);
                r.mode = Pending::Cpp;
            }
        }
        pending_ = std::move(request);
        return {};
    }
    std::optional<Reply> poll(DocumentSession& session) {
        if (!pending_) return {};
        auto& r = *pending_;
        if (!r.current(session)) {
            cancel();
            return {};
        }
        if (Clock::now() >= r.deadline) return result("Rename timed out");
        if (r.mode == Pending::Native) return {};
        if (r.mode == Pending::Local) return result();
        if (r.mode == Pending::Shader) return r.shader.poll();
        if (auto reply = r.cpp.poll()) return reply;
        if (r.cpp.failed()) return result(std::string(r.cpp.status()));
        if (!r.cpp.ready()) return {};
        if (r.ready == Clock::time_point{}) {
            if (auto status = r.sync(session); !status) return result(status.error());
        } else if (Clock::now() >= r.ready && !r.cpp.indexing()) {
            r.cpp.request(LspAction::Rename, r.plan.declaration->range.start, r.after);
            r.ready = Clock::time_point::max();
        }
        return {};
    }
    Status finish(DocumentSession& session, const CrossSymbols& symbols, std::vector<LspEdit>& edits) {
        auto request = std::move(pending_);
        if (!request || !request->current(session) || request->index != symbols.snapshot())
            return fail("Rename source changed");
        if (auto status = request->plan.merge(request->index.get(), request->before, request->after, edits);
            !status) return status;
        return LspEdits{}.apply(session, project.root, edits, request->before,
                                [](const Path& path) {
                                    return HeaderNavigation::access(path) == HeaderNavigation::Access::Editable;
                                }, LspEdits::Operation::Indexed);
    }
};
}
