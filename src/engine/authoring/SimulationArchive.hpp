#pragma once

#include "SimulationInfo.hpp"
#include <Alpha/Engine/SaveFile.hpp>

namespace Alpha::Engine::Authoring {

// Only the Play module knows the game's command type. Reuse the SDK's
// value codec, schema, limits, CRC and atomic replacement for disk tapes.
template<class Replay, unsigned Capacity>
class SimulationArchive {
    using Entry = typename Replay::Entry;
    using Entries = std::vector<Entry>;
    using Path = std::filesystem::path;
    static constexpr std::string_view magic = "ALPHA-REPLAY\2";
    static constexpr std::string_view legacy = "ALPHA-REPLAY\1";
    static constexpr std::size_t ownershipLimit = 8u << 20;

    // Match CommandPolicy::assign for routed input. PlayerPorts owns devices,
    // so its on-disk representation contains just the active players' values.
    static auto fields(auto& entry) {
        if constexpr (requires { typename decltype(entry.commands.players)::ReplayInputs; }) {
            using Inputs = typename decltype(entry.commands.players)::ReplayInputs;
            auto data = std::tie(entry.input, entry.state, entry.audit);
            if constexpr (requires { entry.commands.scene; })
                return std::tuple_cat(std::tuple<Inputs>{}, std::tie(entry.commands.scene), data);
            else return std::tuple_cat(std::tuple<Inputs>{}, data);
        } else return std::tie(entry);
    }
    using Fields = decltype(fields(std::declval<Entry&>()));
    static constexpr bool supported = binary::shape<Fields>() == binary::Shape::value;

    static Status transfer(auto& io, auto& entry) {
        auto data = fields(entry);
        if constexpr (requires { entry.commands.players.captureReplay(std::get<0>(data)); }) {
            auto& inputs = std::get<0>(data);
            if constexpr (std::same_as<decltype(io), binary::Writer&>) {
                entry.commands.players.captureReplay(inputs);
                return binary::transfer(io, data);
            } else {
                if (auto s = binary::transfer(io, data); !s) return s;
                if (!entry.commands.players.restoreReplay(std::move(inputs)))
                    return fail("Invalid replay player IDs");
                return {};
            }
        } else return binary::transfer(io, data);
    }

public:
    static Status save(const Path& file, std::string_view scene, const void* tape, unsigned ticks, unsigned seed = 1) {
        if constexpr (!supported) return fail("Replay commands must contain serializable values");
        else {
            if (!tape || !ticks || ticks > Capacity) return fail("Invalid recording length");
            const auto& entries = *static_cast<const Entries*>(tape);
            if (ticks > entries.size()) return fail("Recording exceeds storage");
            binary::Writer out;
            out.limits.memory = ownershipLimit;
            if (!out.append(magic) || !out.number(std::uint32_t(Replay::frequency)) ||
                !out.number(std::uint32_t(ticks)) || !out.number(std::uint32_t(seed)) || scene.size() > 65535 ||
                !out.number(std::uint16_t(scene.size())) || !out.append(scene) ||
                !out.append(binary::archiveHeader<Fields>()))
                return fail("Cannot write replay header");
            for (unsigned i = 0; i < ticks; ++i)
                if (auto s = transfer(out, entries[i]); !s) return s;
            return writeSaveFile(file, out.bytes);
        }
    }
    static Result<SimulationApi::Recording> load(const Path& file, std::string_view scene) {
        if constexpr (!supported) return fail("Replay commands must contain serializable values");
        else {
            std::error_code ec;
            if (std::filesystem::file_size(file, ec) > (32u << 20) && !ec)
                return fail("Replay exceeds 32 MiB");
            auto bytes = readSaveFile(file);
            if (!bytes) return fail(bytes.error());
            binary::Reader in{*bytes};
            in.limits.memory = ownershipLimit;
            std::uint32_t hz{}, ticks{}, seed{1};
            std::uint16_t length{};
            const bool old = in.bytes.starts_with(legacy);
            if (!binary::openArchive(in, old ? legacy : magic) || !in.number(hz) || !in.number(ticks) ||
                (!old && !in.number(seed)) || !in.number(length))
                return fail("Invalid replay file or version");
            if (hz != Replay::frequency) return fail("Replay tick rate differs from the game");
            if (!ticks || ticks > Capacity) return fail("Invalid replay tick count");
            auto name = in.take(length);
            if (!name || *name != scene) return fail("Replay belongs to another start scene");
            if (!binary::openArchive(in, binary::archiveHeader<Fields>()))
                return fail("Replay command schema differs from the game");
            auto entries = std::make_shared<Entries>(ticks);
            for (auto& entry : *entries)
                if (auto s = transfer(in, entry); !s) return fail(s.error());
            if (!in.bytes.empty()) return fail("Unexpected data at end of replay");
            return SimulationApi::Recording{std::move(entries), ticks, seed};
        }
    }
};
}
