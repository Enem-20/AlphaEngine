#include "Check.hpp"
#include <Alpha/Engine/Runtime.hpp>
#include <Alpha/Engine/SceneWorld.hpp>

#include <algorithm>
#include <cmath>
#include <thread>

using namespace Alpha::Engine;

namespace {
constexpr std::string_view tile = R"(mtllib ../ignored.mtl
v 0 0 0
v 1 0 0
v 1 1 0
v 0 1 0
vt 0 0
vt 1 0
vt 1 1
vt 0 1
vt 0.25 0.5
vn 0 0 2
)";

constexpr std::string_view scene = R"(; FBX 7.4.0 project file
FBXHeaderExtension: {
    FBXHeaderVersion: 1003
    FBXVersion: 7400
}
Objects: {
    Geometry: 1, "Geometry::Slope", "Mesh" {
        Vertices: *9 { a: 0,0,0, 1,0,1, 0,1,0 }
        PolygonVertexIndex: *3 { a: 0,1,-3 }
    }
    Model: 2, "Model::Mirrored", "Mesh" {
        Properties70: {
            P: "Lcl Translation", "Lcl Translation", "", "A",3,2,1
            P: "Lcl Scaling", "Lcl Scaling", "", "A",-2,3,1
        }
    }
    Model: 3, "Model::Offset", "Mesh" {
        Properties70: {
            P: "GeometricTranslation", "Vector3D", "Vector", "",-5,0,0
        }
    }
}
Connections: {
    C: "OO",1,2
    C: "OO",2,0
    C: "OO",1,3
    C: "OO",3,0
}
)";

void checkTriangles(const Model& mesh, std::size_t vertices) {
    CHECK(mesh.vertices.size() == vertices && mesh.indices.size() == 6);
    for (auto index : mesh.indices) CHECK(index < vertices);
    for (std::size_t i = 0; i < mesh.indices.size(); i += 3) {
        const auto& a = mesh.vertices[mesh.indices[i]];
        const auto& b = mesh.vertices[mesh.indices[i + 1]];
        const auto& c = mesh.vertices[mesh.indices[i + 2]];
        CHECK((b.x - a.x) * (c.y - a.y) > (b.y - a.y) * (c.x - a.x));
    }
}

void checkWorldModel(Runtime& runtime, const std::filesystem::path& root) {
    MUST(writeDocumentFile(root / "region.bin", "level"));
    constexpr unsigned bytes = 4 * sizeof(ModelVertex) + 6 * sizeof(std::uint32_t);
    constexpr WorldRegion regions[]{{"region.bin", {}, 1, 2}};
    constexpr WorldAsset files[]{{"quad.obj", WorldAssetKind::Model, bytes}};
    constexpr unsigned ids[]{0}, offsets[]{0, 1};
    const WorldAssetPlan plan{files, ids, offsets, bytes, bytes};
    WorldAssets<1, detail::StreamModels<Runtime>> assets;
    WorldStream<1> stream;
    MUST(assets.open(runtime, plan, 1));
    MUST(stream.open(runtime, regions, {}, 256, assets.stage()));
    for (unsigned n = 0; n < 10000 && !stream.usage().resident; ++n) {
        MUST(stream.update(runtime, {}));
        std::this_thread::yield();
    }
    CHECK(stream.usage().resident && assets.usage().ram == bytes && assets.usage().loads == 1);
    const MeshRef quad{"quad.obj"};
    auto snapshot = MUST(quad.load(runtime.resources()));
    const MeshHandle retained = snapshot.handle();
    CHECK(retained);
    MUST(stream.update(runtime, {10, 0, 0}));
    CHECK(!stream.usage().resident && !assets.usage().ram && assets.usage().releases == 1 && !assets.usage().failures);
    checkTriangles(*snapshot, 4);
    constexpr WorldAsset lod[]{{"quad.obj", WorldAssetKind::Detail, bytes}};
    AssetStream<Runtime, 1> detailStream;
    MUST(detailStream.open(runtime, lod, bytes, bytes, {.operationsPerFrame = 1}));
    for (unsigned i = 0; i < 10000 && detailStream.status("quad.obj") != AssetState::Ready; ++i) {
        detailStream.request("quad.obj");
        detailStream.update();
        CHECK(detailStream.usage().operations <= 1);
        std::this_thread::yield();
    }
    CHECK(detailStream.status("quad.obj") == AssetState::Ready && detailStream.usage().loads == 1);
    auto fresh = MUST(quad.load(runtime.resources()));
    CHECK(fresh.handle() && snapshot.handle() == retained);
    detailStream.close();
    checkTriangles(*fresh, 4);
    checkTriangles(*snapshot, 4);
}
}

int main(int argc, char** argv) {
    CHECK(argc == 3);
    const std::filesystem::path root = "model-data";
    const auto quad = std::string(tile) + "f 1/1/1 2/2/1 3/3/1 4/4/1\n";
    MUST(writeDocumentFile(root / "quad.obj", quad));
    MUST(writeDocumentFile(root / "seam.obj", std::string(tile) +
        "f 1/1/1 2/2/1 3/3/1\nf 1/5/1 3/3/1 4/4/1\n"));
    MUST(writeDocumentFile(root / "scene.fbx", scene));

    auto runtime = MUST(Runtime::create({.workers = 3, .assetRoot = root, .headless = true}));
    MUST(runtime.loadModule(argv[1]));
    MUST(runtime.loadModule(argv[2]));
    checkWorldModel(runtime, root);
    auto load = [&](const char* path) { return runtime.resources().load<Model>(path); };
    const auto flat = MUST(load("quad.obj"));
    checkTriangles(*flat, 4);
    for (const auto& v : flat->vertices) {
        CHECK(v.u == v.x && v.v == v.y && v.z == 0);
        CHECK(v.nx == 0 && v.ny == 0 && v.nz == 1);
    }
    const auto seam = MUST(load("seam.obj"));
    checkTriangles(*seam, 5);
    CHECK(std::ranges::any_of(seam->vertices, [](const auto& v) {
        return v.x == 0 && v.y == 0 && v.u == 0.25f && v.v == 0.5f;
    }));

    const auto model = MUST(load("scene.fbx"));
    checkTriangles(*model, 6);
    auto contains = [&](float x, float y, float z) {
        return std::ranges::any_of(model->vertices, [&](const auto& v) {
            return v.x == x && v.y == y && v.z == z;
        });
    };
    CHECK(contains(3, 2, 1) && contains(1, 2, 2) && contains(3, 5, 1));
    CHECK(contains(-5, 0, 0) && contains(-4, 0, 1) && contains(-5, 1, 0));
    for (const auto& v : model->vertices) {
        CHECK(v.u == 0 && v.v == 0 && v.ny == 0 && v.nz > 0);
        CHECK(std::abs(v.nx * v.nx + v.nz * v.nz - 1) < 0.00001f);
        CHECK(std::abs(v.nx - (v.x > 0 ? 0.5f : -1.f) * v.nz) < 0.00001f);
    }

    auto reject = [&](const char* name, std::string_view bytes) {
        MUST(writeDocumentFile(root / name, bytes));
        CHECK_ERROR(load(name));
    };
    reject("broken.obj", std::string(tile) + "f 1 2 99\n");
    reject("truncated.obj", quad + "f 1/1/1");
    const std::string plain = "v 0 0 0\nv 1 0 0\nv 1 1 0\nv 0 1 0\nf 1 2 3 4\n";
    reject("short.obj", plain + "\tf 1 2\n");
    MUST(writeDocumentFile(root / "lines.obj", plain + "l 1 2\np 3\n"));
    checkTriangles(*MUST(load("lines.obj")), 4);
    reject("overflow.obj", "v 0 0 0\nv 1e100 0 0\nv 0 1 0\nf 1 2 3\n");
    reject("empty.obj", tile);
    reject("truncated.fbx", scene.substr(0, scene.find("PolygonVertexIndex")));
    reject("wrong.obj", scene);
    reject("wrong.fbx", quad);

    MUST(runtime.unloadModule("AlphaModel"));
    checkTriangles(*model, 6);
}
