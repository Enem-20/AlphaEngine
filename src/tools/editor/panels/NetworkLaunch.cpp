#include "NetworkLaunch.hpp"
#include "ToolProcess.hpp"
#include <Alpha/Engine/NetworkMonitor.hpp>
#include <Alpha/Engine/SceneSecurity.hpp>
#include <atomic>
#include <mutex>

namespace Editor {
namespace Net = Alpha::Engine::Net;

struct NetworkLaunch::Request {
    std::filesystem::path server;
    unsigned players;
    bool bots, keys;
    Net::Simulation link;
    Mode mode{Mode::Sample};
    Devices devices{Devices::KeyboardPad};
    std::filesystem::path root, module;
    std::string scene;

    unsigned clients() const { return mode == Mode::Peer ? 1 : mode == Mode::Local ? 0 : players; }
    std::vector<std::string> arguments(bool client) const {
        auto utf8 = [](const std::filesystem::path& path) {
            const auto name = path.u8string();
            return std::string(name.begin(), name.end());
        };
        const auto role = client ? (bots ? "client" : "play") :
                          mode == Mode::Local ? "local" : mode == Mode::Peer ? "host" : "server";
        std::vector<std::string> args{utf8(server), role, "0", "127.0.0.1", std::to_string(link.lagMs),
                                      std::to_string(link.jitterMs), std::to_string(link.lossPercent)};
        if (mode != Mode::Sample) {
            args.insert(args.end(), {"--project", utf8(root), "--module", utf8(module)});
            if (!scene.empty()) args.insert(args.end(), {"--scene", scene});
            if (mode == Mode::Local) {
                args.insert(args.end(), {"--devices", devices == Devices::KeyboardPad ? "keyboard-pad" :
                                                     devices == Devices::Pads ? "pads" : "split"});
                return args;
            }
            args.insert(args.end(), {"--players", std::to_string(players)});
            if (mode == Mode::Peer && bots && !client) args.emplace_back("--headless");
        }
        if (keys) args.emplace_back("--keys-stdin");
        if (!client) args.emplace_back("--profile");
        return args;
    }
};

struct NetworkLaunch::Session {
    struct Keys {
        static constexpr unsigned stride = 33;
        std::array<unsigned char, 8 * stride> data{};
        static_assert(sizeof(data) <= 512);
        ~Keys() {
            volatile unsigned char* bytes = data.data();
            for (unsigned i = 0; i < data.size(); ++i) bytes[i] = 0;
        }
        std::string_view view(unsigned first, unsigned count) const {
            return {reinterpret_cast<const char*>(data.data() + first * stride), count * stride};
        }
    };
    mutable std::mutex mutex;
    State state{true, "Starting server..."};
    std::atomic<bool> closing{};
    std::jthread worker; // joined before state is destroyed

    void close(std::string message) {
        std::lock_guard lock(mutex);
        if (!closing.exchange(true)) state.message = std::move(message);
    }

    static std::string diagnostic(const Alpha::Engine::Status& result, std::string_view output, bool project) {
        // Do not show monitor packets or the startup handshake as diagnostics.
        std::string_view last;
        while (!output.empty()) {
            auto end = output.find_first_of("\r\n");
            auto line = output.substr(0, end);
            if (!line.empty() && line != Net::Monitor::ready && !line.starts_with(Net::Monitor::prefix))
                last = line.substr(0, 256);
            if (end == output.npos) break;
            output.remove_prefix(end + 1);
        }
        if (project && (last.contains("module") || last.contains("Play API") || last.contains("alphaPlay")))
            return "Build Module and retry. " + std::string(last);
        return last.empty() ? result.error() : result.error() + " " + std::string(last);
    }

    void run(const Request& request, std::stop_token stop) {
        auto stopped = [&] { return stop.stop_requested() || closing.load(); };
        auto server = request.arguments(false);
        std::string out;
        if (request.mode == Mode::Local) {
            auto result = ToolProcess{}.run(server, out, stopped, "Local game", false, 2048);
            if (!stopped()) close(result ? "Local game closed" : diagnostic(result, out, true));
            return;
        }
        const auto count = request.clients();
        Keys keys;
        if (request.keys) for (unsigned i = 0; i < count; ++i) {
            auto* slot = keys.data.data() + i * Keys::stride;
            // The peer host owns player 1 locally. Only player 2 needs a key.
            *slot = static_cast<unsigned char>(request.mode == Mode::Peer ? 2 : i + 1);
            if (auto s = Net::SceneCredentials::generate(std::span<unsigned char, 32>(slot + 1, 32)); !s) {
                close(s.error());
                return;
            }
        }
        using Clock = std::chrono::steady_clock;
        auto deadline = Clock::now() + std::chrono::seconds(10);
        std::vector<std::jthread> clients;
        auto client = [&](unsigned index) {
            std::string out;
            auto cmd = request.arguments(true);
            auto result = ToolProcess{}.run(cmd, out, stopped, "Client", false, 2048, keys.view(index, request.keys));
            if (!stopped()) close(result ? "Client closed" : diagnostic(result, out, request.mode != Mode::Sample));
        };
        auto line = [&](std::string_view text) {
            if (text.ends_with('\r')) text.remove_suffix(1);
            if (text == Net::Monitor::ready && clients.empty() && !stopped()) {
                deadline = Clock::now() + std::chrono::seconds(15);
                for (unsigned i = 0; i < count && !stopped(); ++i)
                    clients.emplace_back(client, i);
                std::lock_guard lock(mutex);
                if (!closing) state.message = "Starting " + std::to_string(count) + (count == 1 ? " client" : " clients");
            } else if (text.starts_with(Net::Monitor::prefix) && !clients.empty()) {
                Net::Profile sample;
                if (!Net::Monitor::parse(text, sample)) return;
                const auto connected = sample.latest().peers;
                if (connected >= count) deadline = Clock::time_point::max();
                std::lock_guard lock(mutex);
                if (!closing && (!state.profile.active() || state.profile.latest().peers != connected))
                    state.message = std::to_string(connected) + "/" + std::to_string(count) + " clients connected";
                state.profile = sample;
            }
        };
        std::string pending;
        bool overflow{};
        auto consume = [&](std::string_view bytes) {
            for (char c : bytes) {
                if (c == '\n') {
                    if (!overflow) line(pending);
                    pending.clear();
                    overflow = false;
                } else if (pending.size() < Net::Monitor::capacity)
                    pending.push_back(c);
                else
                    overflow = true;
            }
        };
        auto result = ToolProcess{}.run(
            server, out,
            [&] {
                if (Clock::now() > deadline)
                    close(clients.empty() ? "Server did not send ALPHA_READY" : "Client connection timed out");
                return stopped();
            },
            "Server", false, 2048, keys.view(0, request.keys ? count : 0), consume);
        if (!stopped()) close(result ? "Server closed" : diagnostic(result, out, request.mode != Mode::Sample));
        clients.clear();
    }
};

NetworkLaunch::NetworkLaunch() = default;
NetworkLaunch::~NetworkLaunch() = default;
void NetworkLaunch::start(const std::filesystem::path& executable, unsigned count, bool bots, Net::Simulation link,
                          bool supplyKeys) {
    launch({executable, count, bots, supplyKeys, link});
}
void NetworkLaunch::startProject(const std::filesystem::path& server, const std::filesystem::path& root,
                                 const std::filesystem::path& module, std::string_view scene, unsigned players,
                                 bool bots, Net::Simulation link, Mode mode, Devices devices) {
    launch({server, players, bots, mode != Mode::Local, mode == Mode::Local ? Net::Simulation{} : link,
            mode, devices, root, module, std::string(scene)});
}
void NetworkLaunch::launch(Request request) {
    stop();
    session_ = std::make_unique<Session>();
    std::error_code ec;
    if (request.players < 1 || request.players > 8 ||
        ((request.mode == Mode::Peer || request.mode == Mode::Local) && request.players != 2)) {
        session_->state = {false, "Invalid player count"};
        return;
    }
    if (!request.server.is_absolute() || !std::filesystem::is_regular_file(request.server, ec)) {
        session_->state = {false, "Missing AlphaServer. Build the editor first."};
        return;
    }
    if (request.mode != Mode::Sample) {
        if (!request.root.is_absolute() || !std::filesystem::is_directory(request.root, ec) ||
            request.scene.contains('\0')) {
            session_->state = {false, "Invalid project or scene"};
            return;
        }
        if (!request.module.is_absolute() || !std::filesystem::is_regular_file(request.module, ec)) {
            session_->state = {false, "Build Module and retry. Missing game module."};
            return;
        }
    }
    if (request.mode == Mode::Local) session_->state.message = "Local game / 2 players";
    if (request.mode == Mode::Peer) session_->state.message = "Starting host...";
    session_->worker = std::jthread([s = session_.get(), request = std::move(request)](std::stop_token token) {
        s->run(request, token);
        std::lock_guard lock(s->mutex);
        s->state.running = false;
    });
}
void NetworkLaunch::stop() { session_.reset(); }
void NetworkLaunch::poll(State& result) const {
    if (!session_) return;
    std::lock_guard lock(session_->mutex);
    result = session_->state;
    if (result.running) result.profile.expire(std::chrono::steady_clock::now());
}
} // namespace Editor
