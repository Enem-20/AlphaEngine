#include "Check.hpp"
#include "TestAsset.hpp"
#include <Alpha/Engine/Runtime.hpp>
#include <array>
#include <barrier>

using namespace Alpha::Engine;

namespace {
void concurrentLoads(Runtime& runtime, const char* file, const char* first, const char* second) {
    const auto resources = runtime.resources();
    constexpr int rounds = 12;
    std::array<std::future<void>, 4> callers;
    std::barrier start(callers.size() + 1);
    for (auto& caller : callers) {
        caller = std::async(std::launch::async, [&] {
            for (int round = 0; round < rounds; ++round) {
                start.arrive_and_wait();
                auto pending = resources.loadAsync<Swatch>(file);
                MUST(resources.unload(file));
                auto loaded = MUST(resources.load<Swatch>(file));
                for (const auto& color : {loaded, MUST(pending.get())}) {
                    CHECK(color->rgba == std::array<std::uint8_t, 4>{255, 128, 64, 128} ||
                          color->rgba == std::array<std::uint8_t, 4>{128, 64, 32, 128});
                }
                start.arrive_and_wait();
            }
        });
    }
    for (int round = 0; round < rounds; ++round) {
        start.arrive_and_wait();
        MUST(runtime.loadModule(round % 2 ? second : first));
        start.arrive_and_wait();
        const auto stable = MUST(resources.load<Swatch>(file));
        CHECK(stable->rgba[0] == (round % 2 ? 128 : 255));
        CHECK(MUST(resources.loadAsync<Swatch>(file).get()).get() == stable.get());
    }
    for (auto& caller : callers) caller.get();
}
}

int main(int argc, char** argv) {
    CHECK(argc == 6);
    const std::filesystem::path root = "asset-data";
    constexpr auto file = "accent.swatch";
    constexpr auto alias = "accent.CoLoR";
    MUST(writeDocumentFile(root / file, "#ff804080"));
    MUST(writeDocumentFile(root / alias, "#ff804080"));

    const AssetRef<Swatch> reference{file};
    const auto saved = MUST(serialize(reference));
    const auto restored = MUST(deserialize<AssetRef<Swatch>>(saved));
    CHECK(restored.path == file);
#if ALPHA_DOCUMENT_FORMATS
    for (const auto format : {"json", "cbor"}) {
        const auto bytes = MUST(serialize(reference, format));
        CHECK(MUST(deserialize<AssetRef<Swatch>>(bytes, format)).path == file);
    }
#endif

    Asset<Swatch> original, replacement;
    std::optional<AssetWatch<Swatch>> retained;
    std::future<Result<Asset<Swatch>>> pending;
    {
        auto runtime = MUST(Runtime::create({.workers = 4, .assetRoot = root, .headless = true}));
        const auto resources = runtime.resources();
        MUST(runtime.loadModule(argv[1]));
        CHECK_ERROR(restored.load(resources));
        MUST(runtime.loadModule(argv[2]));

        std::array<Asset<Swatch>, 64> reads;
        MUST(runtime.jobs().parallelFor(reads.size(), [&](std::size_t i) {
            const auto path = i % 2 ? file : "./accent.swatch";
            reads[i] = i % 4 < 2 ? MUST(resources.load<Swatch>(path))
                                 : MUST(resources.loadAsync<Swatch>(path).get());
        }, 1));
        original = reads.front();
        CHECK(MUST(restored.load(resources)).get() == original.get());
        CHECK(original && original.version() && original->rgba == std::array<std::uint8_t, 4>{255, 128, 64, 128});
        CHECK(MUST(resources.load<Swatch>(alias))->rgba == original->rgba);
        for (const auto& asset : reads)
            CHECK(asset.get() == original.get() && asset.version() == original.version());

        CHECK_ERROR(resources.load<Texture>(file));
        CHECK_ERROR(resources.watch<AudioClip>(file));
        CHECK_ERROR(resources.loadAsync<AudioClip>(file).get());
        auto live = MUST(resources.watch<Swatch>(file));
        retained.emplace(live);
        CHECK(live.current().get() == original.get());
        CHECK_ERROR(runtime.loadModule(argv[4]));
        CHECK(!MUST(runtime.hasModule("ConflictingLoader")));
        CHECK(MUST(resources.load<Swatch>(file)).get() == original.get());
        MUST(runtime.loadModule(argv[5]));
        auto* preview = MUST(runtime.createObject("Preview"));
        MUST(preview->addBehaviour("SwatchPreview", file));
        MUST(runtime.tick(0.01f));
        CHECK(preview->transform().position.x == 255);

        auto queued = resources.loadAsync<Swatch>(file);
        MUST(runtime.loadModule(argv[3]));
        CHECK(MUST(queued.get()).get() == original.get());
        replacement = MUST(resources.load<Swatch>(file));
        CHECK(MUST(restored.load(resources)).get() == replacement.get());
        CHECK(live.current().get() == replacement.get());
        CHECK(replacement.get() != original.get() && replacement.version() != original.version());
        CHECK(replacement->rgba == std::array<std::uint8_t, 4>{128, 64, 32, 128});
        CHECK(MUST(resources.loadAsync<Swatch>(alias).get())->rgba == replacement->rgba);
        MUST(runtime.tick(0.01f));
        CHECK(preview->transform().position.x == 128);
        concurrentLoads(runtime, file, argv[2], argv[3]);
        auto lastGood = live.current();
        CHECK(lastGood->rgba == replacement->rgba);

        MUST(writeDocumentFile(root / file, "#4090ff"));
        CHECK(live.current().get() == lastGood.get());
        test::edited(runtime, file);
        MUST(runtime.tick(0.01f));
        const auto edited = MUST(resources.loadAsync<Swatch>(file).get());
        CHECK(live.current().get() == edited.get());
        CHECK(preview->transform().position.x == 64);
        CHECK(edited.get() != replacement.get() && edited.version() != replacement.version());
        CHECK(edited->rgba == std::array<std::uint8_t, 4>{64, 144, 255, 255});
        MUST(resources.unload(file));
        const auto refreshed = MUST(resources.load<Swatch>(file));
        CHECK(live.current().get() == refreshed.get());
        CHECK(refreshed.get() != edited.get() && refreshed.version() != edited.version());
        CHECK(refreshed->rgba == edited->rgba);

        MUST(writeDocumentFile(root / file, "#ff00zzff"));
        test::edited(runtime, file);
        const auto invalid = resources.load<Swatch>(file);
        CHECK(!invalid && invalid.error().find("Invalid hex channel") != std::string::npos);
        MUST(runtime.tick(0.01f));
        CHECK(live.current().get() == refreshed.get() && live.error() == invalid.error());
        CHECK(preview->transform().position.x == 64);
        MUST(writeDocumentFile(root / file, "#002244"));
        test::edited(runtime, file);
        MUST(runtime.tick(0.01f));
        const auto recovered = live.current();
        CHECK(preview->transform().position.z == 68);
        CHECK(live.error().empty() && recovered->rgba[2] == 68);
        pending = resources.loadAsync<Swatch>(file);
        MUST(runtime.unloadModule("TestAssetLoader"));
        CHECK(live.current().get() == recovered.get() && !live.error().empty());
        CHECK_ERROR(resources.load<Swatch>(file));
        CHECK_ERROR(resources.load<Swatch>(alias));
    }
    CHECK(original->rgba[0] == 255 && replacement->rgba[0] == 128);
    CHECK(retained->current().get() == original.get() && !retained->error().empty());
    CHECK(MUST(pending.get())->rgba == std::array<std::uint8_t, 4>{0, 34, 68, 255});
}
