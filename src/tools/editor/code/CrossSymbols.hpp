#pragma once

#include "CrossIndex.hpp"
#include "EditorProject.hpp"
#include <chrono>
#include <future>

namespace Editor {
class CrossSymbols {
    using Clock = std::chrono::steady_clock;
    using Path = std::filesystem::path;
    using Snapshot = std::shared_ptr<const CrossIndex>;
    Path fixed_, root_, active_;
    unsigned head_{}, saved_{};
    std::uint64_t draftsRevision_{}, generation_{}, running_{}, published_{};
    Clock::time_point due_{}, next_{};
    bool changed_{}, scan_{}, force_{}, queued_{};
    CrossScanner::Drafts drafts_;
    CrossScanner scanner_;
    Snapshot index_;
    std::stop_source stop_;
    std::future<Snapshot> job_;
    std::shared_ptr<const std::string> visible_;
    std::size_t prefix_{}, suffix_{};
    unsigned sequence_{};

    void preserve(const auto& doc) {
        if (!visible_) return;
        std::size_t first{}, last{};
        if constexpr (requires { doc.lastEdit(); }) {
            auto edit = doc.lastEdit();
            if (edit.first >= 0 && sequence_ + 1 == edit.sequence) {
                first = std::min(prefix_, edit.pos);
                last = std::min(suffix_, doc.text.size() - edit.delta - edit.pos - edit.removed);
            }
        }
        auto limit = std::min(visible_->size(), doc.text.size());
        auto front = std::min({limit, prefix_, first + 512});
        while (first < front && (*visible_)[first] == doc.text[first]) ++first;
        auto end = std::min({suffix_, limit - first, last + 512});
        while (last < end && (*visible_)[visible_->size() - last - 1] == doc.text[doc.text.size() - last - 1])
            ++last;
        prefix_ = first;
        suffix_ = std::min(last, limit - first);
    }
    const SymbolSource* source(const auto& doc) const {
        if (!index_) return nullptr;
        auto found = index_->files.find(doc.path);
        return found == index_->files.end() ? nullptr : found->second.get();
    }

    bool select() {
        const auto& root = fixed_.empty() ? project.root : fixed_;
        if (root_ == root) return !root.empty();
        stop_.request_stop();
        stop_ = {};
        root_ = root;
        active_.clear();
        head_ = saved_ = draftsRevision_ = 0;
        ++generation_;
        drafts_.clear();
        visible_.reset();
        index_.reset();
        changed_ = false;
        scan_ = force_ = queued_ = !root_.empty();
        return !root_.empty();
    }
    void pump() {
        if (job_.valid()) {
            if (job_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
            auto result = job_.get();
            if (running_ == generation_) {
                published_ = running_;
                index_ = std::move(result);
                auto active = drafts_.find(active_);
                visible_ = active == drafts_.end() ? nullptr : active->second.text;
                prefix_ = suffix_ = visible_ ? visible_->size() : 0;
            }
        }
        if (changed_) return;
        if (Clock::now() >= next_) scan_ = queued_ = true;
        if (!queued_) return;
        if (scan_) next_ = Clock::now() + std::chrono::seconds(3);
        running_ = generation_;
        job_ = std::async(std::launch::async, &CrossScanner::build, &scanner_, root_, drafts_, index_,
                          scan_, force_, stop_.get_token());
        queued_ = scan_ = force_ = false;
    }
    void capture(const auto& session) {
        CrossScanner::Drafts next;
        std::size_t bytes{};
        auto add = [&](const auto& doc) {
            if (doc.path.empty()) return;
            auto local = doc.path.lexically_relative(root_);
            if (local.empty() || *local.begin() == ".." || *local.begin() == "external" || *local.begin() == "build")
                return;
            const auto utf8 = local.generic_u8string();
            const std::string label(utf8.begin(), utf8.end());
            if (!SymbolSource::accepts(label)) return;
            auto revision = doc.history().head();
            auto old = drafts_.find(doc.path);
            if (doc.text.size() > ProjectFileIndex::maxBytes || bytes + doc.text.size() > 8 * 1024 * 1024) {
                next.emplace(doc.path, CrossScanner::Draft{revision, {}, true});
                return;
            }
            if (old != drafts_.end() && old->second.text && old->second.revision == revision &&
                *old->second.text == doc.text) next.insert(*old);
            else if (SymbolSource::candidate(label, doc.text))
                next.emplace(doc.path, CrossScanner::Draft{revision, std::make_shared<const std::string>(doc.text)});
            else {
                next.emplace(doc.path, CrossScanner::Draft{revision, {}});
                return;
            }
            bytes += doc.text.size();
        };
        add(session.current());
        session.eachDraft(add);
        bool same = index_ && published_ + 1 == generation_ && !job_.valid() && !queued_ &&
                    next.size() == drafts_.size();
        if (same) {
            auto old = drafts_.begin();
            for (auto& [path, draft] : next) {
                if (old->first != path || draft.text != old->second.text || draft.limited != old->second.limited) {
                    same = false;
                    break;
                }
                ++old;
            }
        }
        drafts_ = std::move(next);
        changed_ = false;
        if (same && !scan_) {
            published_ = generation_;
            return;
        }
        queued_ = true;
    }

  public:
    using Hit = SymbolSource::Hit;
    struct Range {
        std::size_t begin, end;
        bool definition;
        std::string_view kind;
    };
    explicit CrossSymbols(Path root = {}) : fixed_(std::move(root)) {}
    ~CrossSymbols() { stop_.request_stop(); }
    static CrossSymbols& shared() {
        static CrossSymbols symbols;
        return symbols;
    }
    void refresh() {
        if (!select()) return;
        ++generation_;
        scan_ = force_ = queued_ = true;
        pump();
    }
    void rescan() {
        if (!select()) return;
        ++generation_;
        scan_ = queued_ = true;
        pump();
    }
    Snapshot snapshot() const {
        return generation_ == published_ ? index_ : nullptr;
    }
    void observe(const auto& session) {
        if (!select()) return;
        auto& doc = session.current();
        const auto& history = doc.history();
        const bool switched = active_ != doc.path || session.draftsRevision() != draftsRevision_;
        if (switched || head_ != history.head() || saved_ != history.saved()) {
            if (active_ != doc.path) visible_.reset();
            else if (head_ != history.head()) preserve(doc);
            if constexpr (requires { doc.lastEdit(); }) sequence_ = doc.lastEdit().sequence;
            scan_ |= switched || saved_ != history.saved();
            active_ = doc.path;
            head_ = history.head();
            saved_ = history.saved();
            draftsRevision_ = session.draftsRevision();
            ++generation_;
            changed_ = true;
            due_ = Clock::now() + std::chrono::milliseconds(switched ? 0 : 85);
        }
        if (changed_ && Clock::now() >= due_) capture(session);
        pump();
    }
    bool busy() const { return changed_ || queued_ || job_.valid(); }
    std::optional<Hit> at(const auto& doc, std::size_t offset) const {
        if (!index_ || generation_ != published_ || offset >= doc.text.size()) return {};
        auto file = source(doc);
        if (!file || file->size != doc.text.size() ||
            (file->revision && file->revision != doc.history().head())) return {};
        std::optional<Hit> hit;
        index_->each(*file, offset, offset + 1, [&](const Hit& source, const SymbolSource::Key& key) {
            hit = source;
            hit->kind = std::get<0>(key);
            hit->scope = std::get<1>(key);
        });
        return hit;
    }
    void each(const auto& doc, std::size_t begin, std::size_t end, auto&& visit) const {
        auto file = source(doc);
        if (!file || begin >= end || end > doc.text.size()) return;
        auto range = [&](std::size_t from, std::size_t to, std::size_t origin) {
            const auto left = std::max(begin, from), right = std::min(end, to);
            if (left >= right) return;
            index_->each(*file, origin + left - from, origin + right - from, [&](const Hit& hit, const auto& key) {
                if (hit.begin < origin || hit.end - origin > to - from) return;
                visit(Range{hit.begin - origin + from, hit.end - origin + from, hit.definition, std::get<0>(key)});
            });
        };
        if (file->size == doc.text.size() && (!file->revision || file->revision == doc.history().head()))
            return range(0, file->size, 0);
        if (!visible_ || active_ != doc.path || visible_->size() != file->size || doc.history().head() != head_)
            return;
        range(0, prefix_, 0);
        range(doc.text.size() - suffix_, doc.text.size(), file->size - suffix_);
    }
    std::vector<LspLocation> locations(const Hit& hit, LspAction action) const {
        if (!index_ || generation_ != published_) return {};
        return index_->locations(hit, action);
    }
    void complete(std::string_view kind, std::string_view scope, auto&& offer) {
        if (!select()) return;
        pump();
        if (index_) index_->complete(kind, scope, offer);
    }
    void local(auto&& offer) {
        if (!select()) return;
        pump();
        if (index_) index_->local(active_, offer);
    }
};
}
