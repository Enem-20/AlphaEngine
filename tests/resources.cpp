#include "Check.hpp"
#include <Alpha/Engine/Runtime.hpp>
#include <array>
#include <barrier>
#include <fstream>
#include <latch>
#include <vector>

using namespace Alpha::Engine;
namespace fs = std::filesystem;

namespace {

class Player {
    std::string name_;
#if ALPHA_HAS_STATIC_REFLECTION
    const int health_;
    [[=Alpha::Engine::transient]] int cached_{};
#else
    int health_{};
    int cached_{};
#endif
public:
    Player(std::string name, int health) : name_(std::move(name)), health_(health) {}
#if !ALPHA_HAS_STATIC_REFLECTION
    Player() = default;
    static auto fields(auto& self) { return std::tie(self.name_, self.health_); }
#endif
    void cache() { cached_ = health_; }
    bool matches(std::string_view name, int health) const {
        return name_ == name && health_ == health && cached_ == 0;
    }
};

void typedResources(const fs::path& module, const fs::path& root) {
    std::future<Result<Player>> queued;
    RuntimeResources retained;
    std::shared_ptr<int> pinned;
    {
        auto runtime = MUST(Runtime::create({.workers = 2, .assetRoot = root, .headless = true}));
        auto resources = runtime.resources();
        retained = resources;
        auto key = std::string_view("active");
        auto handle = MUST(resources.add(key, 52));
        CHECK(MUST(resources.handle<int>(key)) == handle && *resources.get(handle) == 52);
        pinned = MUST(resources.loadSharedAsync<int>(key).get());
        MUST(resources.unload(key));
        CHECK(!resources.get(handle) && *pinned == 52);
        Player source("Alex", 75);
        source.cache();
        CHECK_ERROR(resources.save("player.asav", source));
        CHECK_ERROR(resources.load<Player>("player.asav"));
        MUST(runtime.loadModule(module));
        const auto watched = fs::path("profiles") / "watched.asav";
        MUST(resources.save(watched, 10));
        auto watch = MUST(resources.watch<int>(watched));
        auto old = watch.current();
        MUST(resources.saveAsync(watched, 20).get());
        CHECK(*watch.current() == 20 && *old == 10 && watch.error().empty());

        const auto roundTrip = [&](const std::string& path) {
            MUST(resources.save(path, source));
            CHECK(MUST(resources.load<Player>(path)).matches("Alex", 75));
            const auto file = root / path;
            CHECK(MUST(loadFile<Player>(file)).matches("Alex", 75));
            auto first = MUST(runtime.loadResource(path).get());
            std::error_code ec;
            const auto stamp = fs::last_write_time(file, ec);
            CHECK(!ec);
            MUST(resources.saveAsync(path, Player("Alex", 76)).get());
            fs::last_write_time(file, stamp, ec);
            CHECK(!ec);
            auto second = MUST(runtime.loadResource(path).get());
            CHECK(second.version != first.version && second.bytes != first.bytes);
            CHECK(MUST(resources.loadAsync<Player>(path).get()).matches("Alex", 76));
            CHECK_ERROR(resources.load<int>(path));
        };
        roundTrip("profiles/hero.asav");
#if ALPHA_DOCUMENT_FORMATS
        roundTrip("profiles/hero.JSON");
        roundTrip("profiles/hero.cbor");
        MUST(registerFormat("profile", makeFormat(Alpha::Json::Codec{})));
        roundTrip("hero.profile");
        MUST(unregisterFormat("profile"));
#else
        CHECK_ERROR(resources.save("hero.json", source));
        CHECK_ERROR(resources.save("hero.cbor", source));
#endif
        const std::u8string name = u8"игрок.asav";
        const std::string utf8(name.begin(), name.end());
        MUST(resources.save(utf8, source));
        CHECK(MUST(resources.load<Player>(utf8)).matches("Alex", 75));
        auto data = MUST(readDocumentFile(root / name));
        data.back() ^= 1;
        MUST(writeDocumentFile(root / name, data));
        MUST(resources.unload(utf8));
        CHECK_ERROR(resources.load<Player>(utf8));

        for (auto path : {"", ".", "../escaped.asav", "profiles/../../escaped.asav", "unknown.xyz"})
            CHECK_ERROR(resources.save(path, source));
        const auto absolute = (root / "hero.asav").u8string();
        CHECK_ERROR(resources.save(std::string(absolute.begin(), absolute.end()), source));
        CHECK_ERROR(resources.saveAsync(std::string("foo.asav\0suffix", 15), source).get());

        std::error_code ec;
        const auto link = root / "outside";
        fs::create_directory_symlink(root.parent_path(), link, ec);
        if (!ec || fs::is_symlink(link, ec)) {
            CHECK_ERROR(resources.save("outside/escaped.asav", source));
            CHECK_ERROR(resources.load<Player>("outside/escaped.asav"));
        }
        auto save = resources.saveAsync("queued.asav", source);
        MUST(runtime.loadModule(module));
        MUST(save.get());
        queued = resources.loadAsync<Player>("queued.asav");
        MUST(runtime.unloadModule("AlphaResources"));
        CHECK_ERROR(resources.save("queued.asav", source));
    }
    CHECK(MUST(queued.get()).matches("Alex", 75));
    CHECK_ERROR(retained.load<int>("profiles/watched.asav"));
    CHECK_ERROR(retained.saveAsync("queued.asav", 1).get());
    CHECK_ERROR(retained.loadSharedAsync<int>("active").get());
    CHECK(*pinned == 52);
}

void queuedAcrossPublication(const fs::path& module, const fs::path& root) {
    auto runtime = MUST(Runtime::create({.workers = 1, .assetRoot = root, .headless = true}));
    MUST(runtime.loadModule(module));
    for (bool unload : {false, true}) {
        const auto version = MUST(runtime.loadResource("binary").get()).version;
        std::latch entered(1), queued(1);
        auto observer = runtime.jobs().submit([&] {
            entered.count_down();
            queued.wait();
            for (;;) {
                auto result = runtime.loadResource("binary").get();
                if (!result) {
                    CHECK(unload && result.error() == "No resource provider loaded");
                    return;
                }
                if (result->version != version) {
                    CHECK(!unload && result->bytes == "new content");
                    return;
                }
            }
        });
        entered.wait();
        auto old = runtime.loadResource("binary");
        queued.count_down();
        if (unload) MUST(runtime.unloadModule("AlphaResources"));
        else MUST(runtime.loadModule(module));
        observer.get();
        CHECK(MUST(old.get()).version == version);
    }
    CHECK_ERROR(runtime.invalidateResource("binary"));
}

void concurrentReplacements(Runtime& runtime, const fs::path& module) {
    constexpr int rounds = 12;
    std::array<std::future<void>, 4> producers;
    std::barrier phase(producers.size() + 1);
    for (auto& producer : producers) {
        producer = std::async(std::launch::async, [&] {
            for (int round = 0; round < rounds; ++round) {
                phase.arrive_and_wait();
                std::array<std::future<Result<Resource>>, 16> reads;
                for (auto& read : reads) read = runtime.loadResource("binary");
                MUST(runtime.invalidateResource("binary"));
                for (auto& read : reads) {
                    const auto result = MUST(read.get());
                    CHECK(result.bytes == "new content" && result.version);
                }
                phase.arrive_and_wait();
            }
        });
    }
    for (int round = 0; round < rounds; ++round) {
        phase.arrive_and_wait();
        MUST(runtime.loadModule(module));
        phase.arrive_and_wait();
    }
    for (auto& producer : producers) producer.get();
}

}

int main(int argc, char** argv) {
    CHECK(argc == 2);
    std::error_code error;
    const auto root = fs::current_path(error) / "resource-data";
    CHECK(!error);
    fs::create_directories(root, error);
    CHECK(!error);
    const auto otherRoot = root.parent_path() / "resource-data-other";
    fs::create_directories(otherRoot, error);
    CHECK(!error);
    const auto write = [](const fs::path& path, std::string_view bytes) {
        std::ofstream output(path, std::ios::binary);
        output.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        output.close();
        CHECK(output.good());
    };
    const auto file = root / "binary";
    const std::u8string name = u8"ресурс.txt";
    write(file, {"a\0b", 3});
    write(otherRoot / "binary", "alt");
    write(root / "empty", "");
    write(root / name, "UTF-8");
    write(root.parent_path() / "outside.txt", "outside");

    const auto readVersion = [](Runtime& runtime, std::string_view expected) {
        const auto resource = MUST(runtime.loadResource("binary").get());
        CHECK(resource.bytes == expected && resource.version != 0);
        return resource.version;
    };
    auto other = MUST(Runtime::create({.workers = 2, .assetRoot = otherRoot, .headless = true}));
    MUST(other.loadModule(argv[1]));
    auto otherVersion = readVersion(other, "alt");
    std::future<Result<Resource>> pending;
    {
        auto runtime = MUST(Runtime::create({.workers = 4, .assetRoot = root, .headless = true}));
        CHECK_ERROR(runtime.loadResource("binary").get());
        MUST(runtime.loadModule(argv[1]));
        std::vector<std::future<Result<Resource>>> reads;
        for (int i = 0; i < 128; ++i) reads.push_back(runtime.loadResource("binary"));
        MUST(runtime.loadModule(argv[1]));
        const auto first = MUST(reads.front().get());
        CHECK(first.bytes == std::string("a\0b", 3));
        for (std::size_t i = 1; i < reads.size(); ++i)
            CHECK(MUST(reads[i].get()).version == first.version);
        const auto next = readVersion(runtime, first.bytes);
        CHECK(next != first.version);
        CHECK(MUST(runtime.loadResource("./binary").get()).version == next);
        CHECK(readVersion(other, "alt") == otherVersion);
        CHECK(MUST(runtime.loadResource("empty").get()).bytes.empty());
        CHECK(MUST(runtime.loadResource(std::string(name.begin(), name.end())).get()).bytes == "UTF-8");

        const auto stamp = fs::last_write_time(file, error);
        CHECK(!error);
        write(file, "xyz");
        fs::last_write_time(file, stamp, error);
        CHECK(!error);
        MUST(runtime.invalidateResource("binary"));
        CHECK_ERROR(runtime.invalidateResource("../outside.txt"));
        CHECK_ERROR(runtime.loadResource(std::string("binary\0suffix", 13)).get());
        const auto changed = readVersion(runtime, "xyz");
        CHECK(changed != next);
        CHECK(readVersion(other, "alt") == otherVersion);
        MUST(other.invalidateResource("binary"));
        const auto refreshed = readVersion(other, "alt");
        CHECK(refreshed != otherVersion);
        otherVersion = refreshed;
        CHECK(readVersion(runtime, "xyz") == changed);

        MUST(runtime.jobs().parallelFor(128, [&](std::size_t i) {
            if (i % 4 == 0) {
                MUST(runtime.invalidateResource("binary"));
            } else {
                readVersion(runtime, "xyz");
                CHECK(readVersion(other, "alt") == otherVersion);
            }
        }));
        const auto afterBatch = readVersion(runtime, "xyz");
        CHECK(afterBatch != changed);
        write(file, "new content");
        CHECK(readVersion(runtime, "new content") != afterBatch);
        concurrentReplacements(runtime, argv[1]);
        CHECK_ERROR(runtime.loadResource("missing").get());
        CHECK_ERROR(runtime.loadResource("../outside.txt").get());
        const auto absolute = file.u8string();
        CHECK_ERROR(runtime.loadResource(std::string(absolute.begin(), absolute.end())).get());
        fs::create_symlink(root.parent_path() / "outside.txt", root / "link", error);
        if (!error || fs::is_symlink(root / "link", error))
            CHECK_ERROR(runtime.loadResource("link").get());
        pending = runtime.loadResource("binary");
    }
    CHECK(MUST(pending.get()).bytes == "new content");
    CHECK(readVersion(other, "alt") == otherVersion);
    queuedAcrossPublication(argv[1], root);
    typedResources(argv[1], root);
}
