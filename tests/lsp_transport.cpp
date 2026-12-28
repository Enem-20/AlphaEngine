#include "../src/tools/editor/code/LspTransport.hpp"

#include <chrono>
#include <cstdio>
#include <string_view>
#include <thread>

#if defined(_WIN32)
#include <fcntl.h>
#include <io.h>
#endif

namespace {
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

int server(std::string_view mode) {
#if defined(_WIN32)
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    if (mode == "echo") {
        std::size_t size{};
        if (std::scanf("Content-Length: %zu", &size) != 1 || size != 200000) return 1;
        for (char c : std::string_view("\r\n\r\n"))
            if (std::getchar() != c) return 2;
        std::string packet(size, '\0');
        if (std::fread(packet.data(), 1, size, stdin) != size) return 3;
        std::fputs("diagnostic\n", stderr);
        std::fputs("Content-Type: application/vscode-jsonrpc; charset=utf-8\r\ncontent-len", stdout);
        std::fflush(stdout);
        std::this_thread::sleep_for(20ms);
        std::printf("gth:\t%zu\r\n\r\n%sContent-Length: 2\r\n\r\n{}", size, packet.c_str());
    } else if (mode == "hang") {
        std::fputs("Content-Length: 2\r\n\r\n{}", stdout);
        std::fflush(stdout);
        std::this_thread::sleep_for(30s);
    } else if (mode == "short") {
        std::fputs("Content-Length: 2\r\n\r\n{", stdout);
    } else if (mode == "duplicate") {
        std::fputs("Content-Length: 2\r\nContent-Length: 2\r\n\r\n{}", stdout);
    } else {
        std::fputs("Content-Length: 999999999\r\n\r\n", stdout);
    }
    return 0;
}

bool waitFor(auto&& condition) {
    const auto deadline = Clock::now() + 5s;
    while (!condition()) {
        if (Clock::now() >= deadline) return false;
        std::this_thread::sleep_for(2ms);
    }
    return true;
}
}

int main(int argc, char** argv) {
    if (argc == 3 && std::string_view(argv[2]) == "one \"argument\" \\") return server(argv[1]);
    if (argc != 1) return 1;
    const auto file = std::filesystem::absolute(argv[0]);
    Editor::LspTransport stream;
    auto start = [&](const char* mode) {
        return stream.start(file, {mode, "one \"argument\" \\"}, file.parent_path());
    };
    const std::string payload = "\"\xc3\xa9" + std::string(199996, 'x') + "\"";
    std::string response;
    if (stream.send("{}") || !start("echo") || start("echo") || !stream.send(payload)) return 2;
    if (!waitFor([&] { return !stream.running(); }) || !stream.poll(response) || response != payload ||
        !stream.poll(response) || response != "{}" || stream.poll(response))
        return 3;
    for (auto mode : {"short", "duplicate", "large"}) {
        if (!start(mode) || !waitFor([&] { return !stream.running(); }) || stream.error().empty() ||
            stream.poll(response))
            return 4;
    }
    if (!start("hang") || !waitFor([&] { return stream.poll(response); })) return 5;
    if (!stream.send(payload)) return 6;
    unsigned queued{};
    while (queued < 2048 && stream.send("{}")) ++queued;
    if (!queued || queued == 2048) return 7;
    const auto stop = Clock::now();
    stream.stop();
    if (stream.running() || Clock::now() - stop > 2s || stream.poll(response)) return 8;
    if (!stream.start(file / "missing", {}, {}) || !waitFor([&] { return !stream.running(); }) ||
        stream.error().empty())
        return 9;
    auto caller = std::this_thread::get_id();
    unsigned count{};
    auto receive = [&](std::string packet) {
        if (caller == std::this_thread::get_id() || (count == 0 ? packet != payload : packet != "{}"))
            return false;
        ++count;
        return true;
    };
    if (!stream.start(file, {"echo", "one \"argument\" \\"}, file.parent_path(), {}, {}, receive) ||
        !stream.send(payload) || !waitFor([&] { return !stream.running(); }))
        return 10;
    stream.stop();
    if (count != 2) return 11;
    return 0;
}
