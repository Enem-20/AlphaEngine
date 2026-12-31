#include "AssetServer.hpp"
#ifdef _WIN32
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <unistd.h>
#include <csignal>
#endif
#include "Protocol.hpp"
#include <algorithm>
#include <array>
#include <charconv>
#include <cstdio>
#include <cstdlib>
#include <Alpha/Contracts/IO.hpp>
#include <string_view>

namespace Alpha::Sync {
namespace {
namespace fs = std::filesystem;
using namespace std::literals;
using View = std::string_view;
#ifdef _WIN32
using Socket = SOCKET;
constexpr Socket invalid = INVALID_SOCKET;
using Length = int;
void closeSocket(Socket fd) { closesocket(fd); }
#else
using Socket = int;
constexpr Socket invalid = -1;
using Length = socklen_t;
void closeSocket(Socket fd) { close(fd); }
#endif

bool hexadecimal(View s, unsigned n) { return s.size() == n && s.find_first_not_of(digits) == s.npos; }
void append(std::string& out, View name, View data) {
    out += char(name.size() >> 8);
    out += char(name.size());
    for (int shift = 24; shift >= 0; shift -= 8)
        out += char(data.size() >> shift);
    out += name;
    out += data;
}
bool readAsset(const fs::path& root, const std::string& name, std::string& result) {
    if (!allowed(name) || result.size() + 6 + name.size() > maxPayload) return false;
    auto limit = maxPayload - result.size() - 6 - name.size();
#ifdef _WIN32
    auto path = root;
    for (auto& part : fs::path(name)) {
        path /= part;
        auto attr = GetFileAttributesW(path.c_str());
        if (attr == INVALID_FILE_ATTRIBUTES)
            return GetLastError() == ERROR_FILE_NOT_FOUND || GetLastError() == ERROR_PATH_NOT_FOUND;
        if (attr & FILE_ATTRIBUTE_REPARSE_POINT) return false;
    }
    std::error_code ec;
    if (!fs::is_regular_file(path, ec) || fs::canonical(path, ec) != path || ec) return false;
    auto stamp = fs::last_write_time(path, ec);
    if (ec) return false;
    auto size = fs::file_size(path, ec);
    if (ec || size > limit) return false;
    std::string data(size, 0);
    Alpha::IO::InputFile file(path, Alpha::IO::binary);
    if (!file.read(data.data(), size) || file.peek() != EOF || stamp != fs::last_write_time(path, ec) || ec)
        return false;
#else
    int fd = open(root.c_str(), O_DIRECTORY | O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) return false;
    for (auto& part : fs::path(name)) {
        int next = openat(fd, part.c_str(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);
        int code = errno;
        close(fd);
        if (next < 0) return code == ENOENT;
        fd = next;
    }
    struct stat before{}, after{};
    if (fstat(fd, &before) || !S_ISREG(before.st_mode) || std::uintmax_t(before.st_size) > limit) {
        close(fd);
        return false;
    }
    std::string data(before.st_size, 0);
    std::size_t pos = 0;
    while (pos < data.size()) {
        auto n = read(fd, data.data() + pos, data.size() - pos);
        if (n <= 0) break;
        pos += n;
    }
    bool valid = !fstat(fd, &after) && pos == data.size() && before.st_size == after.st_size;
    close(fd);
#ifdef __APPLE__
    valid &= before.st_mtimespec.tv_nsec == after.st_mtimespec.tv_nsec;
#else
    valid &= before.st_mtim.tv_nsec == after.st_mtim.tv_nsec;
#endif
    if (!valid || before.st_mtime != after.st_mtime) return false;
#endif
    append(result, name, data);
    return true;
}

std::string response(Server& server, View request) {
    auto end = request.find(" HTTP/");
    if (!request.starts_with("GET /v1/") || end == request.npos) return "HTTP/1.0 404 Not Found\r\n\r\n";
    auto path = request.substr(4, end - 4);
    if (path.size() < 38 || !hexadecimal(path.substr(4, 32), 32) || path[36] != '/' ||
        !(path.substr(37) == "-" || hexadecimal(path.substr(37), 64)))
        return "HTTP/1.0 404 Not Found\r\n\r\n";
    constexpr View authHeader = "\r\nAuthorization: ";
    auto header = request.find(authHeader);
    if (header == request.npos) return "HTTP/1.0 403 Forbidden\r\n\r\n";
    auto auth = mac(server.key, "request " + std::string(path));
    if (auth.empty()) return "HTTP/1.0 503 Service Unavailable\r\n\r\n";
    auto expected = "Bearer " + hex(auth);
    auto token = request.substr(header + authHeader.size());
    token = token.substr(0, token.find("\r\n"));
    if (token.size() != expected.size() || CRYPTO_memcmp(token.data(), expected.data(), expected.size()))
        return "HTTP/1.0 403 Forbidden\r\n\r\n";
    auto payload = server.snapshot();
    if (!payload) return "HTTP/1.0 503 Service Unavailable\r\n\r\n";
#ifdef ALPHA_SYNC_TEST
    unsigned fault = server.faults.load();
    if (fault < 2) {
        payload->clear();
        append(*payload, "shaders/a.ashader", "bad");
        if (fault == 1) append(*payload, "../x.wav", "x");
        ++server.faults;
    }
#endif
    std::string digest(SHA256_DIGEST_LENGTH, 0);
    SHA256(reinterpret_cast<const unsigned char*>(payload->data()), payload->size(),
           reinterpret_cast<unsigned char*>(digest.data()));
    auto revision = hex(digest);
    if (path.substr(37) == revision) return "HTTP/1.0 304 Not Modified\r\n\r\n";
    auto signature = mac(server.key, "reply " + std::string(path.substr(4, 32)) + revision);
    if (signature.empty()) return "HTTP/1.0 503 Service Unavailable\r\n\r\n";
#ifdef ALPHA_SYNC_TEST
    if (!fault) signature.assign(32, 0);
#endif
    return "HTTP/1.0 200 OK\r\nCache-Control: no-store\r\nContent-Length: " +
           std::to_string(signature.size() + payload->size()) + "\r\n\r\n" + signature + *payload;
}
}

bool Server::valid() const {
    std::error_code ec;
    return port <= 65535 && hexadecimal(key, 64) && fs::is_directory(root, ec) && !files.empty() && files.size() <= 1024 &&
           std::ranges::all_of(files, allowed);
}
std::optional<std::string> Server::snapshot() const {
    std::string data;
    for (auto& name : files)
        if (!readAsset(root, name, data)) return {};
    return data;
}

int Server::serve() {
    if (!valid()) return 2;
#ifdef _WIN32
    WSADATA startup{};
    if (WSAStartup(MAKEWORD(2, 2), &startup)) return 3;
    DWORD timeout = 2000;
#else
    std::signal(SIGPIPE, SIG_IGN);
    timeval timeout{2, 0};
#endif
    auto listener = socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = htons(port);
    Length length = sizeof(address);
    auto* addr = reinterpret_cast<sockaddr*>(&address);
    if (listener == invalid || bind(listener, addr, length) || listen(listener, 8) ||
        getsockname(listener, addr, &length)) {
        if (listener != invalid) closeSocket(listener);
        return 3;
    }
    bound = ntohs(address.sin_port);
    std::printf("AlphaAssetServer listening on 127.0.0.1:%u\n", bound.load());
    std::fflush(stdout);
    while (!stop) {
        fd_set wait;
        FD_ZERO(&wait);
        FD_SET(listener, &wait);
        timeval poll{0, 100000};
        if (select(int(listener) + 1, &wait, nullptr, nullptr, &poll) <= 0) continue;
        auto client = accept(listener, nullptr, nullptr);
        if (client == invalid) continue;
        for (int option : {SO_RCVTIMEO, SO_SNDTIMEO})
            setsockopt(client, SOL_SOCKET, option, reinterpret_cast<const char*>(&timeout), sizeof(timeout));
        std::string request;
        std::array<char, 4096> buffer{};
        while (request.size() < 16384 && !request.contains("\r\n\r\n")) {
            auto n = recv(client, buffer.data(), buffer.size(), 0);
            if (n <= 0) break;
            request.append(buffer.data(), n);
        }
        if (auto end = request.find("\r\n\r\n"); end != request.npos) {
            auto data = response(*this, View(request).substr(0, end + 4));
            for (std::size_t pos = 0; pos < data.size();) {
                auto n = send(client, data.data() + pos, data.size() - pos, 0);
                if (n <= 0) break;
                pos += n;
            }
        }
        closeSocket(client);
    }
    closeSocket(listener);
#ifdef _WIN32
    WSACleanup();
#endif
    return 0;
}
}

#ifndef ALPHA_SYNC_TEST
int main(int argc, char** argv) {
    Alpha::Sync::Server server;
    std::error_code ec;
    if (argc < 3 || !std::getenv("ALPHA_ASSET_KEY")) {
        std::fprintf(stderr, "Set ALPHA_ASSET_KEY and run AlphaAssetServer ROOT FILE...\n");
        return 2;
    }
    server.root = std::filesystem::canonical(argv[1], ec);
    if (ec) return 2;
    server.files.insert(argv + 2, argv + argc);
    server.key = std::getenv("ALPHA_ASSET_KEY");
    server.port = 51743;
    if (const char* port = std::getenv("ALPHA_ASSET_PORT")) {
        auto end = port + std::char_traits<char>::length(port);
        auto result = std::from_chars(port, end, server.port);
        if (result.ec != std::errc{} || result.ptr != end) return 2;
    }
    return server.serve();
}
#endif
