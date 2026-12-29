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
    bool operator==(const DirectoryQuery&) const = default;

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
    static bool matches(std::string_view value, std::string_view prefix) {
        auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : int(c); };
        return value.size() >= prefix.size() &&
               std::equal(prefix.begin(), prefix.end(), value.begin(), [&](char a, char b){ return lower(a) == lower(b); });
    }
    static DirectoryPage select(const DirectoryQuery& query, const cli::Records& records) {
        DirectoryPage page;
        const bool depot = query.kind == DirectoryKind::Depots;
        const std::string key = depot ? "name" : query.kind == DirectoryKind::Users ? "User" : "client";
        auto append = [&](bool stream) {
            for (const auto& row : records) {
                if (depot && cli::field(row, "type") != (stream ? "stream" : "local")) continue;
                auto name = cli::field(row, key);
                if (!query.validName(name) || !matches(name, query.prefix)) continue;
                page.options.push_back({std::move(name), stream});
                if (page.options.size() > DirectoryQuery::limit) { page.more = true; break; }
            }
        };
        append(false);
        // Stream depots are informative only. Keep the limited page available to classic Views first.
        if (depot && !page.more) append(true);
        std::ranges::sort(page.options, [](const Option& a, const Option& b) {
            return a.stream != b.stream ? !a.stream : a.name < b.name;
        });
        page.options.erase(std::unique(page.options.begin(), page.options.end()), page.options.end());
        if (page.options.size() > DirectoryQuery::limit) page.options.resize(DirectoryQuery::limit);
        return page;
    }
    static Result<DirectoryPage> read(const std::filesystem::path& root, const DirectoryQuery& query, std::stop_token stop) {
        if (!PerforceConfig::endpoint(query.port)) return cli::fail("Enter a server such as ssl:host:1666");
        if (!query.user.empty() && !PerforceConfig::identifier(query.user)) return cli::fail("Enter a valid user");
        if (!query.prefix.empty() && !query.validName(query.prefix)) return cli::fail("Invalid name prefix");
        cli::Commands commands{root, stop, nullptr, PerforceConfig{query.port, query.user, {}}};
        auto records = commands.p4(query.arguments(), true);
        if (!records) return cli::fail(records.error());
        return select(query, *records);
    }
};

// One cancellable process per dialog. Do not join a running lookup on a
// keystroke, and never publish the result of a superseded query.
class PerforceDirectory {
    using Clock = std::chrono::steady_clock;
    std::optional<DirectoryQuery> wanted_;
    Clock::time_point readyAt_{};
    std::optional<Result<DirectoryPage>> pending_;
    std::atomic<bool> done_{};
    std::jthread worker_;
  public:
    void cancel() {
        wanted_.reset();
        worker_.request_stop();
    }
    void request(DirectoryQuery query, bool typing) {
        if (wanted_ == query) return;
        cancel();
        wanted_ = std::move(query);
        readyAt_ = Clock::now() + std::chrono::milliseconds(typing ? 180 : 0);
    }
    std::optional<Result<DirectoryPage>> poll(const std::filesystem::path& root) {
        if (worker_.joinable()) {
            if (!done_.load(std::memory_order_acquire)) return {};
            const bool stale = worker_.get_stop_token().stop_requested();
            worker_.join();
            if (!stale) {
                wanted_.reset();
                return std::exchange(pending_, {});
            }
            pending_.reset();
        }
        if (wanted_ && Clock::now() >= readyAt_) {
            done_ = false;
            worker_ = std::jthread([this, root, query = *wanted_](std::stop_token stop) {
                pending_ = DirectoryPage::read(root, query, stop);
                done_.store(true, std::memory_order_release);
            });
        }
        return {};
    }
};
} // namespace Editor::Vcs
