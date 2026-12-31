#pragma once
#include "LocalArchive.hpp"
#include "ProjectHistory.hpp"
#include <Alpha/Contracts/IO.hpp>

namespace Editor::Vcs {
// An entirely separate key space from per-file #revisions, pending changes
// and local edit protection. Only submitted, immutable revisions enter it.
class ProjectHistoryCache {
    const LocalArchive& archive_;
    Status put(const std::string& key, std::string_view bytes) const {
        return archive_.store(key, "project-v1", bytes);
    }
    Result<std::string> get(const std::string& key) const { return archive_.load(key, "project-v1"); }

  public:
    explicit ProjectHistoryCache(const LocalArchive& archive) : archive_(archive) {}
    Status store(const std::string& cursor, const ProjectPage& page) const {
        Alpha::IO::Writer out;
        out << page.hasMore << ' ' << page.history.size() << '\n';
        for (const auto& r : page.history)
            out << Alpha::IO::quoted(r.id) << ' ' << Alpha::IO::quoted(r.author) << ' '
                << Alpha::IO::quoted(r.date) << ' ' << Alpha::IO::quoted(r.message) << '\n';
        return put("history/" + cursor, out.view());
    }
    Result<ProjectPage> history(const std::string& cursor) const {
        auto raw = get("history/" + cursor);
        if (!raw) return Alpha::Engine::fail(raw.error());
        Alpha::IO::Reader in(*raw);
        ProjectPage page;
        unsigned count{};
        if (!(in >> page.hasMore >> count) || count > ProjectPage::limit)
            return Alpha::Engine::fail("Incomplete project log");
        for (unsigned i = 0; i < count; ++i) {
            Revision r;
            if (!(in >> Alpha::IO::quoted(r.id) >> Alpha::IO::quoted(r.author) >>
                  Alpha::IO::quoted(r.date) >> Alpha::IO::quoted(r.message)) ||
                !project::changelist(r.id))
                return Alpha::Engine::fail("Invalid cached changelist");
            page.history.push_back(std::move(r));
        }
        return page;
    }
    Status store(const std::string& a, const std::string& b, const std::vector<Change>& changes) const {
        Alpha::IO::Writer out;
        out << changes.size() << '\n';
        for (const auto& c : changes)
            out << Alpha::IO::quoted(c.path) << ' ' << Alpha::IO::quoted(c.from) << ' '
                << Alpha::IO::quoted(c.status) << '\n';
        return put("range/" + a + "/" + b, out.view());
    }
    Result<std::vector<Change>> changes(const std::string& a, const std::string& b) const {
        auto raw = get("range/" + a + "/" + b);
        const bool reverse = !raw;
        if (reverse) raw = get("range/" + b + "/" + a);
        if (!raw) return Alpha::Engine::fail(raw.error());
        Alpha::IO::Reader in(*raw);
        std::vector<Change> result;
        unsigned count{};
        if (!(in >> count)) return Alpha::Engine::fail("Incomplete change list");
        for (unsigned i = 0; i < count; ++i) {
            Change c;
            if (!(in >> Alpha::IO::quoted(c.path) >> Alpha::IO::quoted(c.from) >> Alpha::IO::quoted(c.status)) ||
                !project::valid(c))
                return Alpha::Engine::fail("Invalid cached file change");
            if (reverse) {
                if (c.status == "R")
                    std::swap(c.path, c.from);
                else if (c.status == "A")
                    c.status = "D";
                else if (c.status == "D")
                    c.status = "A";
            }
            result.push_back(std::move(c));
        }
        if (reverse) std::ranges::sort(result, {}, &Change::path);
        return result;
    }
    Status store(const Change& c, const std::string& a, const std::string& b, const RevisionPair& pair) const {
        if (c.status != "A") {
            if (auto s = put("file/" + a + "/" + (c.status == "R" ? c.from : c.path), pair.first); !s) return s;
        }
        if (c.status != "D") return put("file/" + b + "/" + c.path, pair.second);
        return {};
    }
    Result<RevisionPair> compare(const Change& c, const std::string& a, const std::string& b) const {
        return project::compare(c, a, b, [&](const std::string& path, const std::string& revision) {
            return get("file/" + revision + "/" + path);
        });
    }
};
} // namespace Editor::Vcs
