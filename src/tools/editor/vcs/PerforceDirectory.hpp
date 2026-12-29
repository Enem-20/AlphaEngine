#pragma once
#include "DepotView.hpp"
#include "RepositoryCommands.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <thread>

namespace Editor::Vcs {
// Querying the directory must never depend on a partially typed client or
// send a user-name prefix as a login. Only the selected endpoint is required.
enum class DirectoryKind { Users, Workspaces, Depots };

struct DirectoryQuery {
    DirectoryKind kind;
    std::string port, user, prefix;
    // Only user and workspace prefixes are sent to the server.
    bool sameLookup(const DirectoryQuery& other) const {
        return kind == other.kind && port == other.port && user == other.user &&
               (kind == DirectoryKind::Depots || prefix == other.prefix);
    }

    bool validName(std::string_view value) const {
        return kind == DirectoryKind::Depots ? DepotView::validSegment(value) : PerforceConfig::identifier(value);
    }
    static DirectoryQuery make(DirectoryKind kind, const PerforceConfig& connection, const PerforceConfig& saved,
                               std::string_view input) {
        DirectoryQuery result{kind, connection.port, connection.user, std::string(input)};
        if (kind == DirectoryKind::Users)
            result.user = connection.port == saved.port ? saved.user : std::string{};
        return result;
    }
    static constexpr unsigned limit = 200;
    cli::Args arguments() const {
        const auto count = std::to_string(limit + 1);
        if (kind == DirectoryKind::Depots) return {"depots"};
        if (kind == DirectoryKind::Users) {
            cli::Args args{"users", "-m", count};
            if (!prefix.empty()) args.push_back(prefix + "*");
            return args;
        }
        cli::Args args{"clients", "-m", count};
        if (!user.empty()) args.insert(args.end(), {"-u", user});
        if (!prefix.empty()) args.insert(args.end(), {"-E", prefix + "*"});
        return args;
    }
};

struct DirectoryPage {
    struct Option {
        std::string name;
        bool stream{};
        bool operator==(const Option&) const = default;
    };
    std::vector<Option> options;
    bool more{};
};

// Keep only names and depot types. Filter before applying the display limit
// so narrowing a large list can still find entries outside the first page.
struct DirectoryListing {
    using Option = DirectoryPage::Option;
    std::vector<Option> entries;

    static bool matches(std::string_view value, std::string_view prefix) {
        auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : int(c); };
        return value.size() >= prefix.size() &&
               std::equal(prefix.begin(), prefix.end(), value.begin(), [&](char a, char b){ return lower(a) == lower(b); });
    }
    DirectoryPage page(std::string_view prefix) const {
        DirectoryPage page;
        for (const auto& entry : entries) {
            if (!matches(entry.name, prefix)) continue;
            if (page.options.size() == DirectoryQuery::limit) {
                page.more = true;
                break;
            }
            page.options.push_back(entry);
        }
        return page;
    }
    static DirectoryListing parse(const DirectoryQuery& query, const cli::Records& records) {
        DirectoryListing listing;
        const bool depot = query.kind == DirectoryKind::Depots;
        const std::string key = depot ? "name" : query.kind == DirectoryKind::Users ? "User" : "client";
        for (const auto& row : records) {
            const auto type = depot ? cli::field(row, "type") : std::string{};
            if (depot && type != "local" && type != "stream") continue;
            auto name = cli::field(row, key);
            if (query.validName(name)) listing.entries.push_back({std::move(name), type == "stream"});
        }
        // Stream depots are informative only. Keep the limited page available to classic Views first.
        std::ranges::sort(listing.entries, [](const Option& a, const Option& b) {
            return a.stream != b.stream ? !a.stream : a.name < b.name;
        });
        listing.entries.erase(std::unique(listing.entries.begin(), listing.entries.end()), listing.entries.end());
        return listing;
    }
    static Result<DirectoryListing> read(const std::filesystem::path& root, const DirectoryQuery& query,
                                         std::stop_token stop) {
        if (!PerforceConfig::endpoint(query.port)) return cli::fail("Enter a server such as ssl:host:1666");
        if (!query.user.empty() && !PerforceConfig::identifier(query.user)) return cli::fail("Enter a valid user");
        if (query.kind != DirectoryKind::Depots && !query.prefix.empty() && !query.validName(query.prefix))
            return cli::fail("Invalid name prefix");
        cli::Commands commands{root, stop, nullptr, PerforceConfig{query.port, query.user, {}}};
        auto records = commands.p4(query.arguments(), true);
        if (!records) return cli::fail(records.error());
        return parse(query, *records);
    }
};

// One cancellable process per dialog. Do not join a running lookup on a
// keystroke, and never publish the result of a superseded query.
class PerforceDirectory {
    using Clock = std::chrono::steady_clock;
    std::optional<DirectoryQuery> wanted_;
    Clock::time_point readyAt_{};
    // The worker owns the result until joined. Reuse it only while this list is open.
    std::optional<Result<DirectoryListing>> result_;
    bool published_{};
    std::atomic<bool> done_{};
    std::jthread worker_;
  public:
    void cancel() {
        wanted_.reset();
        if (worker_.joinable()) worker_.request_stop();
        else result_.reset();
    }
    void retry() {
        if (!wanted_ || worker_.joinable()) return;
        result_.reset();
        published_ = false;
        readyAt_ = Clock::now();
    }
    void request(DirectoryQuery query, bool typing) {
        published_ = false;
        if (wanted_ && wanted_->sameLookup(query)) {
            wanted_->prefix = std::move(query.prefix);
            return;
        }
        cancel();
        wanted_ = std::move(query);
        const bool debounce = typing && wanted_->kind != DirectoryKind::Depots;
        readyAt_ = Clock::now() + std::chrono::milliseconds(debounce ? 180 : 0);
    }
    std::optional<Result<DirectoryPage>> poll(const std::filesystem::path& root) {
        if (worker_.joinable()) {
            if (!done_.load(std::memory_order_acquire)) return {};
            const bool stale = worker_.get_stop_token().stop_requested();
            worker_.join();
            if (stale) result_.reset();
        }
        if (!wanted_ || published_) return {};
        if (result_) {
            published_ = true;
            if (!*result_) return cli::fail(result_->error());
            return (**result_).page(wanted_->prefix);
        }
        if (Clock::now() >= readyAt_) {
            done_ = false;
            worker_ = std::jthread([this, root, query = *wanted_](std::stop_token stop) {
                result_ = DirectoryListing::read(root, query, stop);
                done_.store(true, std::memory_order_release);
            });
        }
        return {};
    }
};
} // namespace Editor::Vcs
