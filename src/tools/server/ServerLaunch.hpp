#pragma once

#include <Alpha/Engine/SceneSecurity.hpp>
#include <cstdio>
#include <string_view>
#if defined(_WIN32)
#include <fcntl.h>
#include <io.h>
#endif

namespace Alpha::Server {
inline Engine::Status publish(std::string_view line) {
    if (line.empty() || std::fwrite(line.data(), 1, line.size(), stdout) != line.size() ||
        std::fputc('\n', stdout) == EOF || std::fflush(stdout)) return Engine::fail("Network monitor output unavailable");
    return {};
}

// One slot byte and 32 key bytes per player, over a private pipe.
inline Engine::Status readKeys(Engine::Net::SceneCredentials& keys, bool client, unsigned& player, unsigned limit = 8) {
    using namespace Engine;
#if defined(_WIN32)
    if (_setmode(_fileno(stdin), _O_BINARY) == -1) return fail("Cannot open key pipe");
#endif
    unsigned slots{};
    for (int index; (index = std::fgetc(stdin)) != EOF;) {
        if (index < 1 || index > 8 || unsigned(index) > limit || (slots & (1u << index)) || (client && slots))
            return fail("Invalid key slot in editor session");
        Net::scene_security::Key key;
        const auto bytes = std::fread(key.data(), 1, key.size(), stdin);
        auto result = bytes == key.size() ? keys.set(unsigned(index), key) : Status(fail("Incomplete editor key"));
        Net::scene_security::clear(key);
        if (!result) return result;
        slots |= 1u << index;
        if (client) player = unsigned(index);
    }
    if (!slots || std::ferror(stdin)) return fail("Missing editor keys");
    return {};
}

Engine::Status runProject(int argc, char** argv);
}
