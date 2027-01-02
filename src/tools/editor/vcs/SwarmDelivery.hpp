#pragma once
#include "RepositoryCommands.hpp"
#include "SwarmReview.hpp"
#include <set>

namespace Editor::Vcs::perforce {
// All writes go through the configured p4 client. The Swarm URL is for
// display/copy only. Never send a login ticket to a project-supplied URL.
class SwarmDelivery {
    const cli::Commands& commands_;

    Status checkScope(const Changelist& source) const {
        using Alpha::Engine::fail;
        std::set<std::string> pending;
        std::string names;
        for (const auto& file : source.shelf) {
            if (!file.depot.starts_with("//") || file.depot.contains("...") ||
                file.depot.find_first_of("*@#\r\n\t") != file.depot.npos || !pending.insert(file.depot).second)
                return fail("Unsafe or duplicate path in shelf");
            names += file.depot + "\n";
        }
        auto mappings = commands_.p4Files({"where"}, names);
        if (!mappings) return fail(mappings.error());
        for (const auto& row : *mappings) {
            const auto path = pathFromUtf8(cli::field(row, "path")).lexically_relative(commands_.root);
            if (row.find("unmap") || !pending.erase(cli::field(row, "depotFile")) ||
                !cli::safeRelative(cli::utf8(path))) return fail("Shelf contains files outside this project");
            for (const auto& part : path)
                if (cli::localSettings(part)) return fail("Local Perforce settings are protected");
        }
        if (!pending.empty()) return fail("Could not verify every shelf path");
        return {};
    }

    Result<std::string> newShelf(const Changelist& change, auto&& inspect) const {
        using Alpha::Engine::fail;
        // Keep the entire change form, including Files, Jobs and Type. A
        // partial form could move opens back to the default changelist.
        cli::Args options{"-d", cli::utf8(commands_.root)};
        if (!SwarmReview::requested(change.description))
            options.insert(options.end(), {"--field", "Description+=#review"});
        auto form = commands_.run("p4", std::move(options), {"change", "-o", change.id});
        if (!form) return fail(form.error());
        if (form->find('\0') != form->npos || form->size() >= cli::maxMetadata)
            return fail("Cannot verify the Perforce change form");
        std::string_view lines = *form;
        bool numbered{}, owner{}, client{}, files{}, describing{};
        std::string description;
        std::size_t count{};
        while (!lines.empty()) {
            auto line = cli::next(lines, '\n');
            cli::strip(line);
            if (line.starts_with("Change:\t")) numbered = line.substr(8) == change.id;
            if (line.starts_with("User:\t")) owner = line.substr(6) == change.owner;
            if (line.starts_with("Client:\t")) client = line.substr(8) == change.client;
            if (!line.empty() && line.front() != '\t') {
                files = line == "Files:";
                describing = line == "Description:";
            }
            if (describing && line.starts_with('\t')) description += line.substr(1) + "\n";
            if (files && line.starts_with("\t//")) ++count;
        }
        cli::strip(description);
        auto expected = change.description;
        if (!SwarmReview::requested(expected)) expected += "\n#review";
        if (!numbered || !owner || !client || count != change.paths.size() || description != expected)
            return fail("Changelist form changed. Inspect it again before requesting review");
        auto current = inspect(change.id);
        if (!current || *current != change)
            return fail("Files or changelist changed. Inspect it again before requesting review");
        auto sent = commands_.run("p4", {"-d", cli::utf8(commands_.root)}, {"shelve", "-Af", "-i"}, false, *form);
        if (!sent) return fail(sent.error() + ". Check the changelist before retrying");
        return change.id;
    }

    Result<std::string> copyShelf(const Changelist& source, auto&& inspect) const {
        using Alpha::Engine::fail;
        auto original = inspect(source.id);
        if (!original || *original != source)
            return fail("Shelf or workspace changed. Inspect the source before requesting review");
        if (auto s = checkScope(source); !s) return fail(s.error());
        // Adding a keyword to an existing shelf does not trigger Swarm.
        // Publish a server-side copy, including when no files remain open.
        const auto description = SwarmReview::copyDescription(source);
        std::string form = "Change: new\nType: ";
        form += source.restricted ? "restricted" : "public";
        form += "\nDescription:\n\t";
        for (char c : description) {
            if (c == '\r') continue;
            form += c;
            if (c == '\n') form += '\t';
        }
        form += "\n\nFiles:\n";
        auto result = commands_.run("p4", {"-d", cli::utf8(commands_.root)}, {"change", "-i"}, false, form);
        if (!result) return fail(result.error() + ". Check pending changelists before retrying");
        if (!result->starts_with("Change ")) return fail("Check pending changelists for the new review copy");
        const auto id = result->substr(7, result->find(' ', 7) - 7);
        if (!SwarmReview::number(id)) return fail("Cannot identify the pending review copy");
        auto target = inspect(id);
        if (!target || target->id != id || target->submitted || target->shelved || !target->paths.empty() ||
            target->restricted != source.restricted || target->description != description ||
            target->server != source.server || target->owner != source.owner || target->client != source.client)
            return fail("Check the empty review changelist " + id);
        auto current = inspect(source.id);
        if (!current || *current != source)
            return fail("Source changed. Review the source and empty CL " + id);
        auto sent = commands_.p4({"reshelve", "-Af", "-s", source.id, "-c", id});
        if (!sent) return fail(sent.error() + ". Check review copy CL " + id + " before retrying");
        return id;
    }

  public:
    explicit SwarmDelivery(const cli::Commands& commands) : commands_(commands) {}

    Status inspectReview(Changelist& change) const {
        using Alpha::Engine::fail;
        const auto tags = SwarmReview::parse(change.description);
        if (tags.pending || !tags.review.empty()) {
            auto url = commands_.p4({"property", "-l", "-n", "P4.Swarm.URL"}, true);
            if (url && url->size() == 1 && cli::field(url->front(), "name") == "P4.Swarm.URL")
                change.swarmUrl = SwarmReview::link(cli::field(url->front(), "value"), change);
        } else if (change.shelved && !change.submitted) {
            // The source itself is immutable. Rediscover the link even after
            // a restart or a lost acknowledgement on the original client.
            auto copies = commands_.p4({"changes", "-s", "shelved", "-u", change.owner, "-c", change.client,
                                        "-e", change.id, "-l"}, true);
            if (!copies) return fail(copies.error());
            for (const auto& row : *copies) {
                const auto description = cli::field(row, "desc");
                if (SwarmReview::source(description) != change.id) continue;
                auto id = cli::field(row, "change");
                if (cli::field(row, "client") != change.client || cli::field(row, "user") != change.owner ||
                    !SwarmReview::number(id) || id == change.id) continue;
                change.reviewChange = std::move(id);
                break;
            }
        }
        return {};
    }

    Result<Changelist> request(const Changelist& source, auto&& inspect) const {
        using Alpha::Engine::fail;
        if (!SwarmReview::canRequest(source)) return fail("Check the existing Swarm review or changelist keywords");
        if (auto s = commands_.verifyWorkspace(); !s) return fail(s.error());
        auto id = source.shelved ? copyShelf(source, inspect) : newShelf(source, inspect);
        if (!id) return fail(id.error());
        auto result = inspect(*id);
        if (!result || result->id != *id || !result->shelved || result->submitted ||
            result->server != source.server || result->owner != source.owner || result->client != source.client ||
            result->restricted != source.restricted ||
            (!SwarmReview::requested(result->description) && SwarmReview::id(result->description).empty()) ||
            (source.shelved ? result->shelf != source.shelf || SwarmReview::source(result->description) != source.id
                            : result->paths != source.paths || result->actions != source.actions ||
                              result->shelf.size() != source.paths.size()))
            return fail("Cannot confirm the Swarm request. Check CL " + *id + " before retrying");
        return result;
    }
};
} // namespace Editor::Vcs::perforce
