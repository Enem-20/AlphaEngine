#pragma once
#include "ProjectHistory.hpp"
#include <Alpha/Contracts/IO.hpp>
#include <map>

namespace Editor::Vcs::perforce {
// A review may be submitted by a different client. The original shelf is
// evidence of which opens belong to the review, never a source of file data.
class SubmittedMatches {
    using Row = Alpha::Json::Value;
    using Shelf = std::map<std::string, std::string>;
    const cli::Commands& commands_;
    const SyncPlan& plan_;
    std::map<std::string, Shelf> shelves_;

    bool onShelf(const std::string& change, const SyncFile& file, const std::string& action) {
        auto [entry, inserted] = shelves_.try_emplace(change);
        if (inserted) {
            auto result = commands_.p4({"describe", "-s", "-S", change});
            if (!result || result->size() != 1) return false;
            const auto& row = result->front();
            if (!row.find("shelved") || cli::field(row, "status") != "pending" ||
                cli::field(row, "change") != change || cli::field(row, "client") != plan_.client ||
                cli::field(row, "user") != commands_.settings->user) return false;
            for (unsigned i = 0;; ++i) {
                const auto suffix = std::to_string(i);
                auto depot = cli::field(row, "depotFile" + suffix);
                if (depot.empty()) break;
                entry->second.emplace(std::move(depot), cli::field(row, "action" + suffix));
            }
        }
        auto it = entry->second.find(file.depot);
        return it != entry->second.end() && it->second == action;
    }

  public:
    SubmittedMatches(const cli::Commands& commands, const SyncPlan& plan) : commands_(commands), plan_(plan) {}

    // Only a plain, owned open can be retired. Closing a move, integration,
    // type change or lock would lose information even if the bytes matched.
    bool candidate(SyncFile& file, const Row& row) {
        const auto head = cli::field(row, "headAction"), type = cli::field(row, "headType");
        if ((head != "edit" && head != "add") || type.empty() || type.starts_with("symlink")) return false;
        const auto path = commands_.root / pathFromUtf8(file.path);
        std::error_code ec;
        if (std::filesystem::hard_link_count(path, ec) != 1 || ec) return false;
        const auto action = cli::field(row, "action");
        if (action.empty()) return true;
        const auto change = cli::field(row, "change");
        // A newer pending change cannot be the source of this submission.
        const auto pending = project::number(change);
        if (!pending || pending >= project::number(cli::field(row, "headChange"))) return false;
        const auto plus = type.find('+');
        const auto flags = plus == type.npos ? std::string_view{} : std::string_view(type).substr(plus + 1);
        if (action != (file.have.empty() ? "add" : "edit") ||
            cli::field(row, "actionOwner") != commands_.settings->user || cli::field(row, "type") != type ||
            (!file.have.empty() && cli::field(row, "workRev") != file.have) || flags.contains('l') ||
            row.find("ourLock") || row.find("lockGlobal") || row.find("lockOnCommit") || row.find("movedFile") ||
            row.find("resolved") || row.find("unresolved") || row.find("reresolvable") ||
            !onShelf(change, file, action)) return false;
        file.openedChange = change;
        file.restoreReadOnly = plan_.noAllWrite && !flags.contains('w');
        return true;
    }

    // diff -sl cannot verify an add with no #have. Compare the pinned depot
    // revision as raw bytes, not JSON (which can replace non-UTF-8 bytes).
    bool sameAddition(const SyncFile& file) const {
        const auto path = commands_.root / pathFromUtf8(file.path);
        const auto name = cli::escape(path) + "#" + file.revision;
        std::error_code ec;
        const auto size = std::filesystem::file_size(path, ec);
        if (ec) return false;
        Alpha::IO::InputFile in(path, Alpha::IO::binary);
        if (!in) return false;
        if (!size) {
            // An absent revision can also produce empty stdout and exit 0.
            auto stat = commands_.p4({"fstat", "-Ol", "-T", "depotFile,headRev,fileSize", name});
            return stat && stat->size() == 1 && cli::field(stat->front(), "depotFile") == file.depot &&
                   cli::field(stat->front(), "headRev") == file.revision &&
                   cli::field(stat->front(), "fileSize") == "0" && in.peek() == EOF && !in.bad();
        }
        constexpr std::size_t block = 8 * 1024 * 1024;
        char buffer[16384];
        for (std::uintmax_t offset = 0; offset < size;) {
            const auto length = std::min<std::uintmax_t>(block, size - offset);
            // Ask for an extra byte on the last block to reject a local prefix.
            const auto limit = length + (offset + length == size);
            auto data = commands_.run("p4", {"-d", cli::utf8(commands_.root)},
                                      {"print", "-q", "--offset", std::to_string(offset), "--size",
                                       std::to_string(limit), name});
            if (!data || data->size() != length) return false;
            std::string_view bytes = *data;
            while (!bytes.empty()) {
                const auto count = std::min(bytes.size(), sizeof(buffer));
                if (!in.read(buffer, count) || bytes.substr(0, count) != std::string_view(buffer, count)) return false;
                bytes.remove_prefix(count);
            }
            offset += length;
        }
        return in.peek() == EOF && !in.bad();
    }
};
} // namespace Editor::Vcs::perforce
