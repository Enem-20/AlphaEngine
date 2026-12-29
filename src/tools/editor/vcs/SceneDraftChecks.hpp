#pragma once

#include "../asset_editor/OriginSession.hpp"
#include "OfflineEdits.hpp"
#include <chrono>

namespace Editor::Vcs {
inline Status checkSceneDrafts(const std::filesystem::path& root, const std::filesystem::path& cache) {
    using namespace Alpha::Engine;
    namespace fs = std::filesystem;
    const auto index = root / "scene-drafts/assets/scenes.json";
    const auto scene = index.parent_path() / "scenes/Untitled.json";
    const std::string name = "Box.origin.json", child = "Child.origin.json";
    const auto origin = index.parent_path() / "origins" / name;
    const auto nested = origin.parent_path() / child;
    std::error_code ec;
    OfflineEdits::release();
    {
        Document setup(index);
        Scene box{"Origin", {}};
        box.append({"Box", "Rectangle", 20, 20, 16, 16, "#ffffff"});
        auto bytes = serialize(box, "json");
        if (!bytes || !fs::create_directories(origin.parent_path(), ec) || !createDocumentFile(origin, *bytes) ||
            !createDocumentFile(nested, *bytes))
            return fail("Cannot create Origin draft fixture");
        if (auto s = Origin::insert(setup, name); !s) return s;
        setup.edit.data.scenes.push_back({"Second", {}});
        if (auto s = setup.save(); !s) return s;
    }
    if (!OfflineEdits::enabled(root, cache)) return fail("Cannot restore Perforce binding for scene drafts");
    struct Originals {
        std::map<fs::path, std::string> files;
        ~Originals() {
            std::error_code error;
            for (const auto& [path, bytes] : files)
                fs::permissions(path, fs::perms::owner_write, fs::perm_options::add, error);
        }
    } originals;
    constexpr auto writers = fs::perms::owner_write | fs::perms::group_write | fs::perms::others_write;
    for (const auto& path : {index, scene, origin, nested}) {
        auto bytes = readDocumentFile(path);
        if (!bytes) return fail(bytes.error());
        originals.files.emplace(path, std::move(*bytes));
        fs::permissions(path, writers, fs::perm_options::remove, ec);
        if (ec) return fail(ec.message());
    }
    auto paint = [](Document& doc, OriginSession& stage, const std::string& color, std::size_t instance = 0) -> Status {
        stage.document.store();
        stage.document.edit.scene().objects.front().color = color;
        if (auto s = stage.sync(); !s) return s;
        auto& objects = doc.edit.scene().objects;
        if (instance >= objects.size() || objects[instance].color != color)
            return fail("Origin draft did not reach its instance");
        return doc.save();
    };
    {
        Document doc(index);
        if (auto s = doc.load(); !s) return s;
        doc.store();
        std::swap(doc.edit.data.scenes[0], doc.edit.data.scenes[1]);
        doc.edit.page = 1;
        OriginSession stage;
        if (auto s = stage.open(doc, name); !s) return s;
        if (auto s = stage.insert(child); !s) return s;
        if (auto s = paint(doc, stage, "#112233"); !s) return s;
        for (const auto& [path, before] : originals.files)
            if (OfflineEdits::drafted(path) != (path != nested) || readDocumentFile(path) != before ||
                (fs::status(path, ec).permissions() & writers) != fs::perms::none || ec)
                return fail("A local scene save changed the working copy or lost a related draft");
    }
    OfflineEdits::release();
    if (!OfflineEdits::enabled(root, cache)) return fail("Cannot reopen saved scene drafts");
    Document resumed(index);
    if (auto s = resumed.load(); !s) return s;
    resumed.edit.page = 1;
    if (resumed.edit.data.scenes.size() != 2 || resumed.sceneFile() != scene ||
        resumed.edit.scene().objects.size() != 2 || resumed.edit.scene().objects.front().color != "#112233")
        return fail("Scene or index draft lost on restart");
    // The parent link exists only in its draft. Dependency discovery must
    // still find it when propagating a change to the nested definition.
    OriginSession leaf;
    if (auto s = leaf.open(resumed, child); !s) return s;
    if (auto s = paint(resumed, leaf, "#223344", 1); !s) return s;
    OriginSession stage;
    if (auto s = stage.open(resumed, name); !s) return s;
    if (stage.document.edit.scene().objects.front().color != "#112233") return fail("Origin draft lost on restart");
    if (auto s = paint(resumed, stage, "#334455"); !s) return s;
    for (const auto& [path, before] : originals.files) {
        auto draft = OfflineEdits::read(path);
        if (!draft || *draft == before || readDocumentFile(path) != before) return fail("Repeated draft save leaked");
        fs::permissions(path, fs::perms::owner_write, fs::perm_options::add, ec);
        if (ec) return fail(ec.message());
        if (auto s = OfflineEdits::confirmOpened(path); !s) return s;
        if (OfflineEdits::draftMode(path) || readDocumentFile(path) != *draft)
            return fail("Checkout did not apply the saved scene or Origin draft");
    }
    // A checkout can update the file timestamp without changing the open
    // document. Keep editing that same document after applying the drafts.
    fs::last_write_time(index, fs::file_time_type::clock::now() - std::chrono::seconds(10), ec);
    if (ec) return fail(ec.message());
    if (auto s = paint(resumed, stage, "#556677"); !s) return s;
    if (!readDocumentFile(scene).value_or("").contains("#556677") ||
        !readDocumentFile(origin).value_or("").contains("#556677"))
        return fail("Post-checkout save did not reach the working copy");
    auto bytes = readDocumentFile(index);
    if (!bytes || !writeDocumentFile(index, *bytes + " ")) return fail("Cannot change test scene index");
    resumed.store();
    resumed.edit.scene().canvasWidth = 960;
    if (resumed.save() || !resumed.dirty) return fail("Checkout bypassed external scene index change detection");
    return {};
}
} // namespace Editor::Vcs
