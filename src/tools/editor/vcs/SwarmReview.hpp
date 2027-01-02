#pragma once
#include "Repository.hpp"
#include <charconv>

namespace Editor::Vcs {
// Swarm processes the first whitespace-delimited keyword on a shelf event.
// A bare request is not evidence that a review has already been created.
struct SwarmReview {
    static constexpr std::string_view spaces = " \t\r\n";
    static constexpr std::string_view origin = "[Source shelf CL ";
    static bool number(std::string_view text) {
        if (text.empty() || text.front() == '0') return false;
        unsigned value{};
        const auto end = text.data() + text.size();
        const auto [ptr, error] = std::from_chars(text.data(), end, value);
        return error == std::errc{} && ptr == end && value;
    }
    struct Tags {
        std::string_view review;
        bool pending{}, conflict{};
    };
    static Tags parse(std::string_view text) {
        Tags tags;
        while (!text.empty()) {
            auto first = text.find_first_not_of(spaces);
            if (first == text.npos) break;
            text.remove_prefix(first);
            auto token = text.substr(0, text.find_first_of(spaces));
            text.remove_prefix(token.size());
            if (token == "#review" && !tags.pending) tags.pending = true;
            else if (token.starts_with("#review-") && number(token.substr(8)) && tags.review.empty())
                tags.review = token.substr(8);
            else if (token.starts_with("#review") || token.starts_with("#append") ||
                     token.starts_with("#replace") || token == "#wip" || token.starts_with("[review"))
                tags.conflict = true;
        }
        if (tags.pending && !tags.review.empty()) tags.conflict = true;
        return tags;
    }
    static std::string id(std::string_view description) {
        const auto tags = parse(description);
        return tags.conflict ? std::string{} : std::string(tags.review);
    }
    static bool requested(std::string_view description) {
        const auto tags = parse(description);
        return tags.pending && !tags.conflict;
    }
    static bool canRequest(const Changelist& cl) {
        if (cl.submitted || !number(cl.id) || !cl.reviewChange.empty() ||
            cl.description.find_first_not_of(spaces) == cl.description.npos ||
            cl.description.find('\0') != cl.description.npos || cl.description.contains(origin)) return false;
        const auto tags = parse(cl.description);
        if (tags.conflict || !tags.review.empty()) return false;
        return cl.shelved ? !cl.shelf.empty() && !tags.pending : !cl.paths.empty();
    }
    static std::string copyDescription(const Changelist& source) {
        return source.description + "\n\n" + std::string(origin) + source.id + "]\n#review";
    }
    static std::string_view source(std::string_view description) {
        const auto pos = description.rfind(origin);
        if (pos == description.npos || !pos || description[pos - 1] != '\n') return {};
        auto tail = description.substr(pos + origin.size());
        auto end = tail.find("]\n");
        if (end == tail.npos || !number(tail.substr(0, end))) return {};
        return tail.substr(0, end);
    }
    // Used only to construct a clipboard link. Credentials and local file
    // schemes must never be copied from a server property.
    static std::string link(std::string base, const Changelist& cl) {
        if (!base.starts_with("http://") && !base.starts_with("https://")) return {};
        const auto host = base.find("://") + 3;
        if (host == base.size() || base[host] == '/' || base.size() > 2048 ||
            base.find_first_of("@?#\\") != base.npos) return {};
        for (unsigned char c : base) if (c <= 32 || c == 127) return {};
        while (base.ends_with('/')) base.pop_back();
        auto review = id(cl.description);
        return review.empty() ? base + "/changes/" + cl.id : base + "/reviews/" + review;
    }
};
} // namespace Editor::Vcs
