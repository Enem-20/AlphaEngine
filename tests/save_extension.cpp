#include "Check.hpp"
#include <Alpha/Engine/Runtime.hpp>
#include <Alpha/Engine/SaveExtension.hpp>
#include <chrono>
#include <filesystem>
#include <thread>

using namespace Alpha::Engine;

namespace {
struct Journal {
    Runtime* game{};
    SaveExtension* attached{};
    unsigned long long id{}, removeOnCommit{};
    unsigned current{}, pending{}, commits{}, rollbacks{};
    bool reject{}, leaveBytes{}, rejectWrite{};
    float restored{};
    std::thread::id owner = std::this_thread::get_id();

    void bind(SaveExtension& extension) {
        attached = &extension;
        extension.bind(this, [](void* context, FixedWriter& out) -> Status {
            auto& journal = *static_cast<Journal*>(context);
            CHECK(journal.owner == std::this_thread::get_id());
            CHECK(!journal.attached->contains(journal.id));
            auto* object = journal.game->findObject(journal.id);
            CHECK(object);
            auto measure = FixedWriter::measure(73);
            MUST(object->captureRegion(measure));
            CHECK(MUST(measure.finish()) > FixedWriter::headerSize);
            if (journal.rejectWrite) return fail("Write failed");
            return out.write(journal.current);
        }, [](void* context, FixedReader& in) -> Status {
            auto& journal = *static_cast<Journal*>(context);
            CHECK(journal.attached->contains(journal.id));
            CHECK(!journal.attached->contains(0) && !journal.attached->contains(journal.id + (1ull << 32)));
            if (journal.removeOnCommit) {
                CHECK(!journal.game->findObject(journal.removeOnCommit));
                CHECK(journal.attached->contains(journal.removeOnCommit));
            }
            if (journal.leaveBytes) return {};
            if (auto result = in.read(journal.pending); !result) return result;
            if (journal.reject) return fail("Stage failed");
            return {};
        }, [](void* context, bool commit) {
            auto& journal = *static_cast<Journal*>(context);
            CHECK(journal.owner == std::this_thread::get_id());
            CHECK(!journal.attached->contains(journal.id));
            auto* object = journal.game->findObject(journal.id);
            CHECK(object);
            journal.restored = object->transform().position.x;
            if (commit) {
                if (journal.removeOnCommit) MUST(journal.game->destroyObject(journal.removeOnCommit));
                journal.current = journal.pending;
                ++journal.commits;
            } else ++journal.rollbacks;
            journal.pending = 0;
        });
    }
};

void memory(Runtime& runtime, Journal& journal, std::string_view format) {
    auto* player = runtime.findObject(journal.id);
    player->transform().position.x = 9;
    journal.current = 0xff00c2ffu;
    const auto saved = MUST(runtime.serializeGame(format));
    player->transform().position.x = 12;
    journal.current = 27;
    const auto revision = MUST(runtime.sceneRevision());
    const auto before = journal.rollbacks;
    journal.reject = true;
    CHECK_ERROR(runtime.deserializeGame(saved, format));
    journal.reject = false;
    journal.leaveBytes = true;
    CHECK_ERROR(runtime.deserializeGame(saved, format));
    journal.leaveBytes = false;
    CHECK(journal.rollbacks == before + 2 && !journal.pending && journal.current == 27 && journal.restored == 12);
    CHECK(MUST(runtime.sceneRevision()) == revision && runtime.findObject(journal.id) == player);
    auto commits = journal.commits;
    MUST(runtime.deserializeGame(saved, format));
    CHECK(journal.commits == commits + 1 && journal.current == 0xff00c2ffu && journal.restored == 9);
    CHECK(MUST(runtime.serializeGame(format)) == saved);
}

void files(Runtime& runtime, Journal& journal, SaveExtension& extension, const std::filesystem::path& path) {
    journal.current = 82;
    unsigned progress = 72;
    runtime.findObject(journal.id)->transform().position.x = 33;
    auto save = runtime.saveGameAsync(path, progress);
    journal.current = 91;
    progress = 0;
    extension.detach();
    MUST(save.get());
    CHECK_ERROR(runtime.loadGame(path, progress));
    MUST(runtime.attachSaveExtension(extension));
    journal.rejectWrite = true;
    CHECK_ERROR(runtime.saveGame(path));
    CHECK_ERROR(runtime.saveGameAsync(path).get());
    journal.rejectWrite = false;
    journal.reject = true;
    CHECK_ERROR(runtime.loadGame(path, progress));
    CHECK(!progress && !journal.pending && journal.current == 91);
    journal.reject = false;
#if !ALPHA_PACKED_GAME
    struct Other { unsigned items[3]; } other{};
    auto count = journal.rollbacks;
    CHECK_ERROR(runtime.loadGame(path, other));
    CHECK(journal.rollbacks == count + 1 && !journal.pending && journal.current == 91);
#endif
    MUST(runtime.loadGame(path, progress));
    CHECK(progress == 72 && journal.current == 82 && journal.restored == 33);
    MUST(runtime.saveGame(path));
    journal.current = 3;
    MUST(runtime.loadGame(path));
    CHECK(journal.current == 82);
    std::filesystem::remove(path);
}

#if ALPHA_TEST_EXTENSION_ROLLBACK
void rollback(Runtime& runtime, Journal& journal) {
    auto* incoming = MUST(runtime.createObject("Incoming"));
    MUST(incoming->addBehaviour("Lua", "rejectRestore.lua"));
    auto probe = FixedWriter::measure(0);
    CHECK_ERROR(incoming->captureRegion(probe));
    incoming->transform().position.x = 7;
    journal.current = 10;
    auto rejected = MUST(runtime.serializeGame());
    MUST(runtime.destroyObject(incoming->id()));
    runtime.findObject(journal.id)->transform().position.x = 51;
    journal.current = 20;
    auto before = MUST(runtime.serializeGame());
    auto revision = MUST(runtime.sceneRevision());
    auto failures = journal.rollbacks;
    CHECK_ERROR(runtime.deserializeGame(rejected));
    CHECK(MUST(runtime.sceneRevision()) != revision);
    CHECK(journal.rollbacks == failures + 1 && !journal.pending && journal.current == 20 && journal.restored == 51);
    CHECK(MUST(runtime.serializeGame()) == before);
}
#endif
}

int main(int, char** argv) {
    const auto directory = std::filesystem::temp_directory_path() /
        ("alpha-extension-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    CHECK(std::filesystem::create_directory(directory));
    Journal journal;
    SaveExtension extension;
    const Config config{.workers = 1, .headless = true};
    std::string saved;
    {
        auto runtime = MUST(Runtime::create(config, argv[0]));
        journal.game = &runtime;
        journal.id = MUST(runtime.createObject("Player"))->id();
        CHECK_ERROR(runtime.attachSaveExtension(extension));
        const auto legacy = MUST(runtime.serializeGame());
        {
            SaveExtension local;
            journal.bind(local);
            MUST(runtime.attachSaveExtension(local));
            saved = MUST(runtime.serializeGame());
        }
        CHECK(legacy == MUST(runtime.serializeGame()));
        CHECK_ERROR(runtime.deserializeGame(saved));
        MUST(runtime.deserializeGame(legacy));
        journal.bind(extension);
        MUST(runtime.attachSaveExtension(extension));
        MUST(runtime.attachSaveExtension(extension));
        SaveExtension other;
        Journal secondary;
        secondary.bind(other);
        CHECK_ERROR(runtime.attachSaveExtension(other));
        CHECK_ERROR(runtime.deserializeGame(legacy));
        const auto unloaded = MUST(runtime.createObject("Transient"))->id();
        auto withTransient = MUST(runtime.serializeGame());
        MUST(runtime.destroyObject(unloaded));
        journal.removeOnCommit = unloaded;
        MUST(runtime.deserializeGame(withTransient));
        CHECK(!runtime.findObject(unloaded) && !extension.contains(unloaded));
        journal.removeOnCommit = 0;
        memory(runtime, journal, {});
        files(runtime, journal, extension, directory / "game.asav");
#if ALPHA_DOCUMENT_FORMATS && !ALPHA_PACKED_GAME
        memory(runtime, journal, "json");
        memory(runtime, journal, "cbor");
        files(runtime, journal, extension, directory / "game.json");
#endif
#if ALPHA_TEST_EXTENSION_ROLLBACK
        rollback(runtime, journal);
#endif
        journal.current = 35;
        saved = MUST(runtime.serializeGame());
    }
    auto fresh = MUST(Runtime::create(config, argv[0]));
    journal.game = &fresh;
    journal.current = 0;
    MUST(fresh.attachSaveExtension(extension));
    MUST(fresh.deserializeGame(saved));
    CHECK(journal.current == 35 && fresh.findObject(journal.id));
    CHECK(std::filesystem::remove(directory));
}
