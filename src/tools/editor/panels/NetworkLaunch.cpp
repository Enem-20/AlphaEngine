#include "NetworkLaunch.hpp"
#include "ToolProcess.hpp"
#include <Alpha/Engine/NetworkMonitor.hpp>
#include <Alpha/Engine/SceneSecurity.hpp>
#include <atomic>
#include <mutex>

namespace Editor {
namespace Net = Alpha::Engine::Net;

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

    void run(const std::string& path, unsigned count, bool bots, Net::Simulation link, bool supplyKeys,
             std::stop_token stop) {
        Keys keys;
        if (supplyKeys) for (unsigned i = 0; i < count; ++i) {
            auto* slot = keys.data.data() + i * Keys::stride;
            *slot = static_cast<unsigned char>(i + 1);
            if (auto s = Net::SceneCredentials::generate(std::span<unsigned char, 32>(slot + 1, 32)); !s) {
                std::lock_guard lock(mutex);
                state = {false, s.error()};
                return;
            }
        }
        using Clock = std::chrono::steady_clock;
        const auto deadline = Clock::now() + std::chrono::seconds(10);
        auto args = [&](const char* mode) {
            auto command = std::vector<std::string>{path,
                                            mode,
                                            "0",
                                            "127.0.0.1",
                                            std::to_string(link.lagMs),
                                            std::to_string(link.jitterMs),
                                            std::to_string(link.lossPercent)};
            if (supplyKeys) command.emplace_back("--keys-stdin");
            return command;
        };
        auto stopped = [&] { return stop.stop_requested() || closing.load(); };
        std::vector<std::jthread> clients;
        auto client = [&](unsigned index) {
            std::string out;
            auto cmd = args(bots ? "client" : "play");
            auto result = ToolProcess{}.run(cmd, out, stopped, "Client", false, 2048, keys.view(index, supplyKeys));
            if (!stopped()) close(result ? "Client closed" : result.error());
        };
        auto line = [&](std::string_view text) {
            if (text.ends_with('\r')) text.remove_suffix(1);
            if (text == Net::Monitor::ready && clients.empty() && !stopped()) {
                for (unsigned i = 0; i < count; ++i)
                    clients.emplace_back(client, i);
                std::lock_guard lock(mutex);
                if (!closing) state.message = "Local server";
            } else if (text.starts_with(Net::Monitor::prefix) && !clients.empty()) {
                Net::Profile sample;
                if (!Net::Monitor::parse(text, sample)) return;
                std::lock_guard lock(mutex);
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
        std::string out;
        auto server = args("server");
        server.emplace_back("--profile");
        auto result = ToolProcess{}.run(
            server, out,
            [&] {
                if (clients.empty() && Clock::now() > deadline) close("Server did not send ALPHA_READY");
                return stopped();
            },
            "Server", false, 2048, keys.view(0, supplyKeys ? count : 0), consume);
        if (!stopped())
            close(result ? "Server closed" : result.error() + " " + out.substr(0, out.find_first_of("\r\n")));
        clients.clear();
        std::lock_guard lock(mutex);
        state.running = false;
    }
};

NetworkLaunch::NetworkLaunch() = default;
NetworkLaunch::~NetworkLaunch() = default;
void NetworkLaunch::start(const std::filesystem::path& executable, unsigned count, bool bots, Net::Simulation link,
                          bool supplyKeys) {
    stop();
    session_ = std::make_unique<Session>();
    std::error_code ec;
    if (!count || count > 8 || !executable.is_absolute() || !std::filesystem::is_regular_file(executable, ec)) {
        session_->state = {false, "Missing multiplayer executable. Build first."};
        return;
    }
    auto name = executable.u8string();
    session_->worker = std::jthread([s = session_.get(), path = std::string(name.begin(), name.end()), count, bots,
                                     link, supplyKeys](std::stop_token token) {
        s->run(path, count, bots, link, supplyKeys, token);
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
