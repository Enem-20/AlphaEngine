#pragma once

#include "ProfileTimeline.hpp"
#if ALPHA_PROFILE_ALLOCATIONS && ALPHA_EDITOR && !ALPHA_PLAY_MODULE
#include "ProfileHeap.hpp"
#endif

namespace Editor {
class ProfileExport {
    using Profiler = Alpha::Engine::FrameProfiler;
    using Object = Alpha::Json::Object;
    using Array = Alpha::Json::Array;
    using Value = Alpha::Json::Value;
#if ALPHA_PROFILE_ALLOCATIONS
    using Schema = Alpha::Engine::detail::FrameProfileData<true>;
#else
    using Schema = Alpha::Engine::detail::FrameProfileData<false>;
#endif
public:
    static Alpha::Engine::Result<Value> document(const ProfileTimeline& timeline, const Profiler& profiler,
                                                 std::string_view scope = "editor+play", std::string_view scene = {}) {
        auto data = Schema::document(timeline, profiler, scope, scene);
        if (!data) return Alpha::Engine::fail(data.error());
#if ALPHA_PROFILE_ALLOCATIONS && ALPHA_EDITOR && !ALPHA_PLAY_MODULE
        if (ProfileHeap::watching()) {
            const auto heap = ProfileHeap::snapshot();
            Array owners;
            for (const auto& owner : heap.owners)
                owners.emplace_back(Object{{"phase", Schema::label(owner.zone.phase)}, {"name", Schema::label(owner.zone.name)},
                    {"heldBytes", owner.held.bytes}, {"heldCalls", owner.held.calls}});
            (*data)["heap"] = Object{{"heldBytes", heap.held.bytes}, {"heldCalls", heap.held.calls},
                {"omitted", heap.held.omitted}, {"owners", std::move(owners)}};
        }
#endif
        return Value(std::move(*data));
    }
    static Alpha::Engine::Status save(const std::filesystem::path& path,
                                      const ProfileTimeline& timeline, const Profiler& profiler,
                                      std::string_view scope = "editor+play", std::string_view scene = {}) {
        auto data = document(timeline, profiler, scope, scene);
        if (!data) return Alpha::Engine::fail(data.error());
        auto bytes = Alpha::Json::Codec{}.serialize(*data);
        if (!bytes) return Alpha::Engine::fail(bytes.error());
        return Alpha::Engine::createDocumentFile(path, *bytes);
    }
};
}
