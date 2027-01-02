#pragma once
#include "SwarmComments.hpp"
#include "ToolProcess.hpp"
#include <cstdlib>
#include <future>
#include <stop_token>

namespace Editor::Vcs {
// Only an operator-configured host may receive the local user's credentials.
// Never take a service origin from depot properties, comments or project files.
struct SwarmFetch {
    static Result<std::string> url(std::string origin, std::string_view review) {
        using Alpha::Engine::fail;
        while (origin.ends_with('/')) origin.pop_back();
        if (!origin.starts_with("https://") || origin.size()<=8 || origin.size()>2048 ||
            origin[8]=='/' || !SwarmReview::number(review) || origin.contains(".."))
            return fail("Set ALPHA_SWARM_URL to the HTTPS server base URL");
        for (auto c:std::string_view(origin).substr(8))
            if (!(c>='0'&&c<='9') && !(c>='a'&&c<='z') && !(c>='A'&&c<='Z') &&
                std::string_view(".-_:~/").find(c)==std::string_view::npos)
                return fail("Invalid ALPHA_SWARM_URL");
        return origin+"/api/v11/comments/reviews/"+std::string(review)+"?max=1024";
    }
    static Result<SwarmComments> run(std::string id, std::stop_token stop) {
        using Alpha::Engine::fail;
        const char* base=std::getenv("ALPHA_SWARM_URL");
        auto endpoint=url(base ? base : "",id);
        if (!endpoint) return fail(endpoint.error());
        std::vector<std::string> args{"curl","--disable","--silent","--fail","--globoff","--max-time","12",
                                     "--proto","=https","--max-filesize",std::to_string(SwarmComments::maxBytes)};
        if (const char* auth=std::getenv("ALPHA_SWARM_NETRC"); auth && *auth) {
            if (!pathFromUtf8(auth).is_absolute()) return fail("ALPHA_SWARM_NETRC must be an absolute path");
            args.insert(args.end(),{"--netrc-file",auth});
        }
        args.insert(args.end(),{"--url",*endpoint});
        std::string output;
        auto end=std::chrono::steady_clock::now()+std::chrono::seconds(15);
        if (auto s=ToolProcess{}.run(args,output,[&]{return stop.stop_requested() || std::chrono::steady_clock::now()>end;},
                                      "Swarm",true,SwarmComments::maxBytes); !s)
            return fail("Cannot fetch comments. Check curl, server, TLS and netrc credentials.");
        return SwarmComments::decode(output,id);
    }
};
}
