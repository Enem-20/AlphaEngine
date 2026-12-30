#include "Check.hpp"
#include <Alpha/Engine/FixedMesh.hpp>
#include <limits>
#if !ALPHA_PS1
#include <vector>
#endif

using namespace Alpha::Engine;

int main() {
    {
        detail::MeshBackend<3,130> backend;
        detail::MeshTriangle faces[130]{};
        for (unsigned i = 0; i < 130; ++i)
            faces[i].depth = (i % 3 == 0 ? 1.f : 1024.f) + float(i % 13) / 4096;
        const auto* order = backend.depthOrder(faces,130);
        CHECK(order);
        for (unsigned i = 1; i < 130; ++i) {
            const auto a = order[i-1], b = order[i];
            CHECK(a < 130 && b < 130);
            CHECK(faces[a].depth > faces[b].depth || (faces[a].depth == faces[b].depth && a < b));
        }
    }
#if !ALPHA_PS1
    {
        detail::MeshBackend<0,0> backend;
        std::vector<detail::MeshTriangle> faces(8193);
        for (unsigned n : {100u, 4095u, 4096u, 8193u, 17u}) {
            for (unsigned i = 0; i < n; ++i)
                faces[i].depth = (int(i * 11939 % 2001) - 1000) * .0017f;
            faces[1].depth = -0.f;
            faces[2].depth = 0.f;
            const auto* order = backend.depthOrder(faces.data(),n);
            CHECK(order);
            for (unsigned i = 1; i < n; ++i) {
                auto a = order[i-1], b = order[i];
                CHECK(a < n && b < n);
                CHECK(faces[a].depth > faces[b].depth || (faces[a].depth == faces[b].depth && a < b));
            }
        }
    }
#endif
    using Mesh = FixedMesh<3, 3>;
    const Mesh mesh{{{-1,-1,0}, {1,-1,0}, {0,1,0}}, {0,1,2}, 0x224488, true};
    DrawCommand commands[16];
    FrameEncoder encoder(commands, 16);
    {
        FixedMeshRenderer<4, 16, true> deferred;
        static_assert(sizeof(deferred) < sizeof(FixedMeshRenderer<4, 16>));
        CHECK_ERROR(deferred.draw({}, mesh));
        CHECK_ERROR(deferred.begin(0, 240));
        for (unsigned i = 0; i < 2; ++i) {
            MUST(deferred.begin(320, 240));
            MUST(deferred.draw({}, mesh));
            MUST(deferred.submit(encoder));
            CHECK(encoder.frame().count == 1 && commands[0].color == mesh.tint);
            encoder.begin();
        }
    }
    FixedMeshRenderer<4,16> renderer;
    CHECK_ERROR(renderer.draw({}, mesh));
    CHECK_ERROR(renderer.begin(0, 240));
    CHECK_ERROR(renderer.begin(320, 240, {}, Camera3D{180}));
    CHECK_ERROR(renderer.begin(320, 240, {}, {}, 1, 1));
    const Transform view{.position={0,0,5}, .rotation={}};
#if !ALPHA_PS1
    // A shared corner can belong to both a fully visible triangle and
    // one that crosses the viewport. Compare with unshared geometry.
    {
        FixedMeshRenderer<6, 16> indexed;
        FixedMeshRenderer<6, 16> expanded;
        DrawCommand reference[16];
        FrameEncoder other(reference, 16);
        const Vec3 a{-1,-1,0}, b{1,-1,0}, c{0,1,0};
        for (Vec3 d : {Vec3{-1,1,0}, Vec3{-12,1,0}, Vec3{-1,1,5.1f}}) {
            MUST(indexed.begin(320, 240, view, Camera3D{90}));
            MUST(expanded.begin(320, 240, view, Camera3D{90}));
            MUST(indexed.draw({}, FixedMesh<4,6>{{a,b,c,d},{0,1,2,0,2,3}}));
            MUST(expanded.draw({}, FixedMesh<6,6>{{a,b,c,a,c,d},{0,1,2,3,4,5}}));
            MUST(indexed.submit(encoder));
            MUST(expanded.submit(other));
            CHECK(encoder.frame().count >= 2 && encoder.frame().count == other.frame().count);
            for (unsigned i=0; i<encoder.frame().count; ++i)
                for (unsigned j=0; j<4; ++j) {
                    CHECK(commands[i].points[j].x == reference[i].points[j].x);
                    CHECK(commands[i].points[j].y == reference[i].points[j].y);
                }
            encoder.begin();
            other.begin();
        }
    }
#endif
    MUST(renderer.begin(320, 240, view, Camera3D{90}));
    CHECK(renderer.acceleratedVertices() == 0);
    MUST(renderer.draw({}, mesh));
#if ALPHA_PS1
    CHECK(renderer.acceleratedVertices() == 3);
#else
    CHECK(renderer.acceleratedVertices() == 0);
#endif
    MUST(renderer.draw(Transform{.position={0,0,-5}, .rotation={}}, mesh.vertices, mesh.indices, 0xabcdef));
    CHECK(renderer.size() == 2);
    DrawCommand single[1];
    FrameEncoder shortQueue(single, 1);
    CHECK_ERROR(renderer.submit(shortQueue));
    CHECK(!shortQueue.frame().count && renderer.size() == 2);
    MUST(renderer.submit(encoder));
    CHECK(encoder.frame().count == 2 && renderer.size() == 0);
    CHECK(commands[0].color == 0xabcdef && commands[1].color == mesh.tint);
    CHECK(!commands[0].textured() && commands[0].points[0].x == 148);
    const auto* p = commands[1].points;
    CHECK(p[0].x == 136 && p[0].y == 144 && p[1].x == 184 && p[1].y == 144);
    CHECK(p[2].x == 160 && p[2].y == 96 && p[3].x == p[2].x && p[3].y == p[2].y);

    encoder.begin();
    MUST(renderer.begin(320, 240, view, Camera3D{90}));
    const Vec3 quad[]{{-1,-1,0}, {1,-1,0}, {1,1,0}, {-1,1,0}};
    const unsigned indices[]{0,1,2,0,2,3};
    MUST(renderer.draw({}, quad, indices));
    MUST(renderer.submit(encoder));
    CHECK(encoder.frame().count == 2 && commands[1].points[2].x == 136 && commands[1].points[2].y == 96);
    struct Vertex { float x,y,z; unsigned attribute; };
    const Vertex custom[]{{-1,-1,0,1}, {1,-1,0,2}, {0,1,0,3}};
    encoder.begin();
    MUST(renderer.begin(320, 240, view, Camera3D{90}));
    MUST(renderer.draw({}, custom, mesh.indices));
    const Vec3 large[]{{-1024,-1024,0}, {1024,-1024,0}, {0,1024,0}};
    MUST(renderer.draw(Transform{.position={}, .rotation={}, .scale={-1.f/1024,1.f/1024,1}}, large, mesh.indices));
    CHECK(!renderer.acceleratedVertices());
    MUST(renderer.submit(encoder));
    CHECK(encoder.frame().count == 2 && commands[0].points[0].x == 136 && commands[1].points[0].x == 184);
    auto bad = mesh;
    bad.vertices[1].x = std::numeric_limits<float>::quiet_NaN();
    CHECK_ERROR(renderer.draw({}, bad));
    CHECK(!renderer.size() && !renderer.acceleratedVertices());

    encoder.begin();
    MUST(renderer.begin(320, 240, {}, Camera3D{90}, 1, 10));
    MUST(renderer.draw({}, mesh));
    MUST(renderer.draw(Transform{.position={0,0,-15}, .rotation={}}, mesh));
    MUST(renderer.draw(Transform{.position={20,0,-5}, .rotation={}}, mesh));
    MUST(renderer.draw(Transform{.position={0,0,-5}, .rotation={}, .scale={-1,1,1}}, mesh));
    CHECK(!renderer.size());

    const Vec3 crossing[]{{-1,-1,-2}, {1,-1,-2}, {0,1,-.25f}};
    MUST(renderer.draw({}, crossing, mesh.indices));
    CHECK(renderer.size() == 2);
    const unsigned invalid[]{0,1,2,0,1,3};
    CHECK_ERROR(renderer.draw({}, crossing, invalid));
    CHECK(renderer.size() == 2);
    const unsigned repeated[]{0,1,1};
    CHECK_ERROR(renderer.draw({}, crossing, repeated));
    CHECK_ERROR(renderer.draw({}, crossing, 5, mesh.indices, 3));
    CHECK_ERROR(renderer.draw(Transform{.position={}, .rotation={std::numeric_limits<float>::infinity(),0,0}}, mesh));
    FixedMeshRenderer<3,1> small;
    MUST(small.begin(320, 240, {}, Camera3D{90}, 1, 10));
    CHECK_ERROR(small.draw({}, crossing, mesh.indices));
    CHECK(!small.size());
    MUST(renderer.draw(Transform{.position={0,0,-3}, .rotation={0,0,45}, .scale={10,10,1}}, mesh));
    CHECK(renderer.size() > 2);
    MUST(renderer.submit(encoder));
    for (unsigned i = 0; i < encoder.frame().count; ++i)
        for (auto point : commands[i].points)
            CHECK(point.x >= 0 && point.x <= 320 && point.y >= 0 && point.y <= 240);

    const ModelVertex textured[]{{-1,-1,-2,0,0,1,0,0}, {1,-1,-2,0,0,1,1,0}, {0,1,-.25f,0,0,1,.5f,1}};
    encoder.begin();
    MUST(renderer.begin(320, 240, {}, Camera3D{90}, 1, 10));
    renderer.setSurface({}, Sprite{12,20,64,96}, 0xffffff);
    MUST(renderer.draw({}, textured, mesh.indices));
    MUST(renderer.submit(encoder));
    CHECK(encoder.frame().count == 2);
    bool interpolated = false;
    for (unsigned i = 0; i < 2; ++i) {
        CHECK(commands[i].mapping.mapped);
        for (auto uv : commands[i].mapping.corners) {
            CHECK(uv.u >= 12 && uv.u <= 76 && uv.v >= 20 && uv.v <= 116);
            if (uv.v > 20 && uv.v < 116) interpolated = true;
        }
    }
    CHECK(interpolated);
    renderer.setSurface({}, {}, 0xffffff);
    encoder.begin();
    unsigned calls = 0;
    auto shade = [&](const ModelVertex& a, const ModelVertex& b, const ModelVertex& c, unsigned tint) {
        ++calls;
        CHECK(a.nz == 1 && b.nz == 1 && c.nz == 1 && tint == 0xe0e0e0);
        return 0x987654u;
    };
    MUST(renderer.draw({}, textured, 3, mesh.indices, 3, 0xe0e0e0, false, false, shade));
    MUST(renderer.submit(encoder));
    CHECK(calls == 1 && encoder.frame().count > 1);
    for (unsigned i = 0; i < encoder.frame().count; ++i) CHECK(commands[i].color == 0x987654);
    const ModelVertex sparse[]{{-1,-1,-2}, {1,-1,-2}, {0,1,-2}, {-1,-1,1}, {1,-1,1}, {0,1,1}};
    const unsigned mixed[]{3,4,5,0,1,2};
    MUST(small.draw({}, sparse, mixed));
    CHECK(small.size() == 1);
    MUST(small.begin(320, 240, {}, Camera3D{90}, 1, 10));
    const unsigned repeatedBatch[]{0,1,2,3,4,3};
    CHECK_ERROR(small.draw({}, sparse, repeatedBatch));
    CHECK(!small.size() && !small.acceleratedVertices());

    FixedScene<3, Transform, Camera3D, Mesh> scene;
    auto* item = scene.createObject();
    auto* low = scene.createObject();
    auto* high = scene.createObject();
    CHECK(item && low && high);
    CHECK(item->getComponent<Transform>() && item->addComponent(mesh));
    CHECK(!item->removeComponent<Transform>());
    CHECK(low->addComponent(Camera3D{60, 0}));
    high->transform() = view;
    CHECK(high->addComponent(Camera3D{90, 1}));
    encoder.begin();
    MUST(renderer.process(scene, encoder, 320, 240));
    CHECK(encoder.frame().count == 1 && commands[0].points[0].x == 136);
    high->setActive(false);
    encoder.begin();
    MUST(renderer.process(scene, encoder, 320, 240));
    CHECK(!encoder.frame().count);
    low->setActive(false);
    item->setActive(false);
    MUST(renderer.process(scene, encoder, 320, 240));
    CHECK(!encoder.frame().count);
}
