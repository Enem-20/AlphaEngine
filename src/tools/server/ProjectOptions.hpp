#pragma once

#include "ServerLaunch.hpp"
#include <Alpha/Engine/NetworkComponents.hpp>
#include <Alpha/Engine/NetworkMetrics.hpp>
#include <Alpha/Contracts/IO.hpp>
#include <charconv>
#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <optional>

namespace Alpha::Server {
struct ProjectOptions {
    std::filesystem::path root, module;
    std::filesystem::path capture, replay, reference;
    std::filesystem::path screen;
    unsigned tolerance{};
    bool takeScreen{}, screenVulkan{};
    bool recordReference{}, recordReplay{};
    std::string_view scene, mode, devices{"keyboard-pad"};
    Engine::NetworkSession settings;
    Engine::Net::Simulation link;
    unsigned ticks{}, players{2};
    std::optional<unsigned> seed;
    bool headless{}, monitor{}, pipe{};

    bool checking() const { return mode == "check"; }
    bool local() const { return mode == "local" || checking(); }
    bool host() const { return mode == "host"; }
    bool client() const { return settings.role == 2; }

    Engine::Status parse(int argc, char** argv, Engine::Net::SceneCredentials& keys) {
        using Engine::fail;
        mode = argv[1];
        if (mode != "server" && !host() && !local() && mode != "play" && mode != "join" && mode != "client")
            return fail("Project mode must be server, host, join, play, client or local");
        headless = checking() || mode == "server" || mode == "client";
        if (checking()) players = 1;
        settings.role = local() ? 0 : host() || mode == "server" ? 1 : 2;
        settings.secure = !local();
        if (mode == "join") settings.player = 2;
        auto number = [](std::string_view s, unsigned& out) {
            const auto end = s.data() + s.size();
            const auto result = std::from_chars(s.data(), end, out);
            return result.ec == std::errc{} && result.ptr == end;
        };
        if (client() && mode != "join")
            if (auto p = std::getenv("ALPHA_NETWORK_PLAYER"); p && !number(p, settings.player))
                return fail("Invalid ALPHA_NETWORK_PLAYER");
        unsigned position = 0;
        for (int i = 2; i < argc; ++i) {
            std::string_view flag = argv[i];
            if (flag == "--profile") { monitor = true; continue; }
            if (flag == "--keys-stdin") { pipe = true; continue; }
            if (flag == "--headless") { headless = true; continue; }
            if (!flag.starts_with("--")) {
                constexpr std::string_view positional[]{"--frames", "--address", "--lag", "--jitter", "--loss"};
                if (position >= std::size(positional)) return fail("Unexpected project argument");
                flag = positional[position++];
            } else if (++i == argc || std::string_view(argv[i]).starts_with("--"))
                return fail("Missing value for " + std::string(flag));
            const std::string_view value = argv[i];
            if (flag == "--project") root = std::filesystem::path(std::u8string(value.begin(), value.end()));
            else if (flag == "--module") module = std::filesystem::path(std::u8string(value.begin(), value.end()));
            else if (flag == "--scene") scene = value;
            else if (flag == "--screenshot" || flag == "--check-screen") {
                if (!screen.empty() || value.empty()) return fail("Expected one screen reference");
                screen = std::filesystem::path(std::u8string(value.begin(), value.end()));
                takeScreen = flag == "--screenshot";
            } else if (flag == "--screen-backend") {
                if (value != "gl33" && value != "vulkan") return fail("Expected gl33 or vulkan");
                screenVulkan = value == "vulkan";
            }
            else if (flag == "--capture" || flag == "--replay" || flag == "--record" ||
                     flag == "--reference" || flag == "--compare") {
                auto& target = flag == "--capture" ? capture :
                    (flag == "--record" || flag == "--replay") ? replay : reference;
                if (!target.empty() || value.empty()) return fail("Expected one path per output or input");
                target = std::filesystem::path(std::u8string(value.begin(), value.end()));
                if (flag == "--reference") recordReference = true;
                if (flag == "--record") recordReplay = true;
            }
            else if (flag == "--devices") devices = value;
            else if (flag == "--address") {
                if (value.size() >= sizeof(settings.address)) return fail("Invalid IPv4 address");
                std::copy(value.begin(), value.end(), settings.address);
                settings.address[value.size()] = 0;
            } else {
                unsigned n{};
                if (!number(value, n)) return fail("Invalid value for " + std::string(flag));
                if (flag == "--port") settings.port = n;
                else if (flag == "--player") settings.player = n;
                else if (flag == "--players") players = n;
                else if (flag == "--tick-rate") settings.tickRate = n;
                else if (flag == "--frames") ticks = n;
                else if (flag == "--seed") {
                    if (!checking() || seed) return fail("Use --seed once in check mode");
                    seed = n;
                }
                else if (flag == "--pixels-tolerance") tolerance = n;
                else if (flag == "--lag") link.lagMs = n;
                else if (flag == "--jitter") link.jitterMs = n;
                else if (flag == "--loss") link.lossPercent = n;
                else return fail("Unknown project option " + std::string(flag));
            }
        }
        if (checking()) {
            if (players > 2 || ticks > 36000 || (players > 1 && !replay.empty()))
                return fail("Check expects 1-2 players, a single player for replay and at most 36000 frames");
            if (!ticks && (replay.empty() || recordReplay)) ticks = 120;
        } else if (!replay.empty() || !reference.empty()) return fail("Replay and visual comparisons require check mode");
        if (!screen.empty() && (!checking() || screen.extension() != ".bmp"))
            return fail("Screen tests require check mode and a .bmp path");
        if ((tolerance && (screen.empty() || takeScreen)) || tolerance > 255 || (screen.empty() && screenVulkan))
            return fail("Expected --check-screen with per-channel tolerance 0-255");
        if (!capture.empty() && !checking() && !ticks) return fail("Capture requires --frames");
        if (root.empty() || !players || players > 8 || ((host() || mode == "join" || mode == "local") && players != 2))
            return fail("Expected a project and 1-8 players (two for host, join and local)");
        if (link.lagMs > 1000 || link.jitterMs > 1000 || link.lossPercent > 100)
            return fail("Invalid network simulation parameters");
        if (local() && (pipe || monitor || (devices != "keyboard-pad" && devices != "pads" && devices != "split")))
            return fail("Local mode takes --devices keyboard-pad, pads or split and no network credentials");
        if (pipe) {
            unsigned slot = settings.player;
            if (auto s = readKeys(keys, client() || host(), slot, players); !s) return s;
            if (host() && slot != 2) return fail("Host expects one guest key in slot 2");
            if (client()) settings.player = slot;
        }
        if (!settings.valid() || (mode == "join" && settings.player != 2) ||
            (host() && settings.player != 1) || (client() && settings.player > players))
            return fail("Invalid network endpoint or player");
        if (!local() && !pipe) {
            // Never admit extra slots just because their keys are in the environment.
            const auto first = client() ? settings.player : host() ? 2u : 1u;
            const auto last = client() ? settings.player : players;
            bool present{};
            for (unsigned slot = first; slot <= last; ++slot) {
                char name[] = "ALPHA_NETWORK_KEY_1";
                name[sizeof(name) - 2] = char('0' + slot);
                auto* key = std::getenv(name);
                if (!key) continue;
                if (auto s = keys.setHex(slot, key); !s) return s;
                present = true;
            }
            if (!present) return fail("Missing ALPHA_NETWORK_KEY_" + std::to_string(first) + " for this session");
        }
        std::error_code ec;
        root = std::filesystem::absolute(root, ec);
        if (ec) return fail("Cannot resolve project path");
        if (module.empty()) {
#if defined(_WIN32)
            constexpr auto preset = "windows-editor";
#elif defined(__APPLE__)
            constexpr auto preset = "macos-editor";
#else
            constexpr auto preset = "linux-editor";
#endif
            const auto build = root / "build" / preset;
            Alpha::IO::InputFile manifest(build / "editor.project");
            std::string name;
            if (!Alpha::IO::getline(manifest, name) || !Alpha::IO::getline(manifest, name) ||
                name.empty() || std::filesystem::path(name).filename() != name)
                return fail("Missing project module. Run Build Module in AlphaEditor");
            module = build / "bin" / name;
        }
        module = std::filesystem::absolute(module, ec);
        if (ec || !std::filesystem::is_regular_file(module, ec))
            return fail("Missing project module. Run Build Module in AlphaEditor");
        return {};
    }
};
}
