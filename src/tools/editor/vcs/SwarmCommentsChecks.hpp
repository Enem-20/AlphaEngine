#pragma once
#include "SwarmComments.hpp"
#include "SwarmFetch.hpp"

namespace Editor::Vcs {
inline Status checkSwarmComments(const std::filesystem::path& root) {
    using Alpha::Engine::fail;
    constexpr auto sample = R"({"error":null,"data":{"comments":[{
        "10":{"id":10,"topic":"reviews/54","user":"alex","body":"Review text","context":{"review":54,"version":false}},
        "9":{"id":"9","topic":"reviews/54","user":"lee","body":"First\nSecond","taskState":"open",
             "context":{"file":"//depot/Main/Logic.cpp","leftLine":null,"rightLine":23,"version":3,"review":"54"}}
    }]}})";
    auto page = SwarmComments::decode(sample,"54");
    if (SwarmFetch::url("https://example.org/swarm/","54").value_or("") !=
        "https://example.org/swarm/api/v11/comments/reviews/54?max=1024" ||
        SwarmFetch::url("http://host","54") || SwarmFetch::url("https://user@host","54") ||
        SwarmFetch::url("https://host","54?extra") || SwarmFetch::url("https://host/../x","54"))
        return fail("Invalid Swarm API URL handling");
    if (!page || page->entries.size() != 2) return fail("Cannot import grouped Swarm comments");
    const auto& first = page->entries.front();
    if (first.id != 9 || first.left || first.right != 23 || first.version != 3 ||
        first.user != "lee" || first.body != "First\nSecond" || first.task != "open" ||
        first.file != "//depot/Main/Logic.cpp") return fail("Swarm file context or authorship lost");
    if (!SwarmComments::decode(R"({"comments":[{"id":8,"topic":"reviews/54","user":"dev","body":"ok"}]})","54") ||
        SwarmComments::decode(sample,"55") || SwarmComments::decode(sample,"../54") ||
        SwarmComments::decode(R"({"comments":[{"id":8,"topic":"reviews/54","user":"dev","body":"ok","context":{"review":55}}]})","54") ||
        SwarmComments::decode(R"({"comments":[{"id":8,"topic":"reviews/54","user":"dev","body":"ok"},{"id":8,"topic":"reviews/54","user":"dev","body":"ok"}]})","54") ||
        SwarmComments::decode(R"({"error":"failed","comments":[]})","54") ||
        SwarmComments::decode(R"({"comments":[{"id":1}]})","54"))
        return fail("Swarm comments accepted mismatched data or rejected flat records");
    if (auto s = Alpha::Engine::writeDocumentFile(root/"build/reviews/54.json",sample); !s) return s;
    if (!SwarmComments::read(root,"54") || SwarmComments::read(root,"../54"))
        return fail("Invalid Swarm comments file selection");
    return {};
}
}
