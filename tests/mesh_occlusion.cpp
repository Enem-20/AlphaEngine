#include "Check.hpp"
#include "../src/modules/renderer/MeshOcclusion.hpp"
#include "../src/modules/renderer/MeshShell.hpp"

using namespace Alpha::Engine;
using namespace Alpha::Engine::Render;

namespace {
MeshBounds unit() {
    constexpr ModelVertex corners[]{{-.5f,-.5f,-.5f},{.5f,.5f,.5f}};
    MeshBounds box;
    box.update(Model{corners,{}});
    return box;
}
Quad opaque(MeshDraw& mesh) {
    return {.color={1,1,1,1},.blend=MaterialBlend::Opaque,.mesh=&mesh};
}
MeshDraw wall() {
    return {.rowX={2,0,0,0},.rowY={0,-2,0,0},.rowW={0,0,-1,3}};
}

void importedShells() {
    ModelVertex points[8];
    for (unsigned i=0; i<8; ++i)
        points[i]={i & 1 ? 8.f : -2.f, i & 2 ? 2.f : -2.f, i & 4 ? 1.f : 0.f};
    using Indices = std::array<std::uint32_t,6>;
    auto face = [&](Indices triangles) {
        const Model data{std::span{points,4},triangles};
        MeshBounds box;
        box.update(data);
        return meshShell(data,box.center(),box.half());
    };
    CHECK(face({0,1,3,0,3,2}) == MeshShell::Rectangle);
    CHECK(face({2,1,3,2,1,0}) == MeshShell::Rectangle);
    CHECK(face({0,1,3,0,1,2}) == MeshShell::None); // shared outer edge leaves a hole
    CHECK(face({0,1,3,0,3,1}) == MeshShell::None);
    CHECK(face({0,1,3,0,3,99}) == MeshShell::None);
    points[0].x = -1.999f;
    CHECK(face({0,1,3,0,3,2}) == MeshShell::None);
    points[0].x = -2;
    std::uint32_t indices[]{0,1,3,0,2,3, 4,5,7,4,6,7, 0,1,5,0,4,5,
                            2,3,7,2,6,7, 0,2,6,0,4,6, 1,3,7,1,5,7};
    const Model model{points,indices};
    MeshBounds box;
    box.update(model);
    CHECK(meshShell(model,box.center(),box.half()) == MeshShell::Box);
    indices[35] = 3;
    CHECK(meshShell(model,box.center(),box.half()) == MeshShell::None);
    indices[35] = 6; // triangle spanning three varying axes
    CHECK(meshShell(model,box.center(),box.half()) == MeshShell::None);

    MeshDraw wall{.rowX={1,0,0,-3},.rowY={0,-1,0,0},.rowW={0,0,-1,5}};
    MeshDraw target{.rowW={0,0,-1,15}};
    MeshOcclusion view;
    view.occluder(opaque(wall),false,box.center(),box.half());
    CHECK(view.hidden(opaque(target),unit()));
    target.rowX[3]=21;
    CHECK(!view.hidden(opaque(target),unit()));
    target.rowX[3]=0;
    target.rowY[3]=8;
    CHECK(!view.hidden(opaque(target),unit()));

    // A large pivot that cancels in the projection must fail open.
    constexpr ModelVertex distant[]{{100000000.f,100000000.f,0},{100000008.f,100000008.f,1}};
    box.update(Model{distant,{}});
    const MeshDraw cancelled{.rowX={1,0,0,-100000008.f},.rowY={0,-1,0,100000008.f},.rowW={0,0,-1,2}};
    CHECK(box.minimumAspect(cancelled) <= 1.f);
}

void depthAndCoverage() {
    MeshOcclusion view;
    auto front=wall();
    auto back=MeshDraw{.rowW={0,0,-1,8}};
    const auto blocker=opaque(front), target=opaque(back);
    auto bounds=unit();
    CHECK(!view.hidden(target,bounds));
    view.occluder(blocker);
    CHECK(view.hidden(target,bounds));
    CHECK(!view.hidden(blocker,bounds));
    back.rowW[3]=4;
    CHECK(!view.hidden(target,bounds)); // touching the far side of the wall
    back.rowW[3]=4.001f;
    CHECK(!view.hidden(target,bounds)); // smaller than the depth precision margin
    back.rowW[3]=2;
    CHECK(!view.hidden(target,bounds));
    back.rowW[3]=8;
    back.rowX[3]=2.8f;
    CHECK(!view.hidden(target,bounds)); // only partially covered
    back.rowX[3]=0;
    CHECK(view.hidden(target,bounds));
    view.begin();
    CHECK(!view.hidden(target,bounds));
    front.rowW[3]=.54f;
    view.occluder(blocker);
    CHECK(!view.hidden(target,bounds)); // near-plane intersection
    front=wall();
    front.rowY=front.rowX;
    view.occluder(blocker);
    CHECK(!view.hidden(target,bounds));
    front=wall();
    front.rowW[2]=0;
    view.occluder(blocker);
    CHECK(!view.hidden(target,bounds));
    view.occluder(blocker,true); // a real unit quad is planar by design
    CHECK(view.hidden(target,bounds));
    back.rowW[3]=.5f;
    CHECK(!view.hidden(target,bounds));
    back.rowW[3]=8;
    back.rowY[0]=std::numeric_limits<float>::quiet_NaN();
    CHECK(!view.hidden(target,bounds));
    back.rowY[0]=0;
    bounds.update(Model{});
    CHECK(!view.hidden(target,bounds));
}

void exclusions() {
    MeshOcclusion view;
    auto front=wall();
    MeshDraw back{.rowW={0,0,-1,8}};
    auto a=opaque(front),b=opaque(back);
    const auto bounds=unit();
    auto rejected=[&](auto change) {
        view.begin();
        MeshDraw copy=front;
        auto item=opaque(copy);
        change(item);
        view.occluder(item);
        CHECK(!view.hidden(b,bounds));
        view.begin();
        view.occluder(a);
        CHECK(view.hidden(b,bounds));
        copy=back;
        item=opaque(copy);
        change(item);
        CHECK(!view.hidden(item,bounds));
    };
    const ShaderDraw custom{};
    const VertexStream stream{};
    rejected([&](Quad& q){q.shader=&custom;});
    rejected([&](Quad& q){q.mesh->stream=&stream;});
    rejected([](Quad& q){q.pass=3;});
    rejected([](Quad& q){q.visibility=3;});
    rejected([](Quad& q){q.color[3]=.5f;});
    rejected([](Quad& q){q.state.wireframe=true;});
    rejected([](Quad& q){q.state.depthWrite=0;});
    rejected([](Quad& q){q.state.depth=Compare::Off;});
    rejected([](Quad& q){q.state.stencil=Compare::Equal;});
    rejected([](Quad& q){q.state.colorMask=3;});
    rejected([](Quad& q){q.blend=MaterialBlend::Alpha;});
    rejected([](Quad& q){q.overlayWindow=1;});
    rejected([](Quad& q){q.mesh->screen=true;});
    rejected([](Quad& q){q.mesh=nullptr;});
    view.begin();
    for (unsigned slot=0;slot<64;++slot) {
        a.pass=slot;
        view.occluder(a);
    }
    CHECK(view.hidden(b,bounds));
    b.pass=63;
    CHECK(!view.hidden(b,bounds)); // views over the memory budget remain visible
}

void perspectives() {
    // Compare rasterized rejection against an independent ray / box slab
    // intersection for every corner of each rejected box.
    const auto bounds=unit();
    MeshOcclusion view;
    MeshDraw back{.rowW={0,0,-1,9}};
    unsigned hidden{};
    for (unsigned angle=0;angle<40;++angle) {
        const float c=std::cos(.15f*angle),s=std::sin(.15f*angle);
        MeshDraw front{.rowX={2.5f*c,0,.65f*s,.4f},.rowY={0,2,0,-.3f},.rowW={-2.5f*s,0,.65f*c,3}};
        view.begin();
        view.occluder(opaque(front));
        for (int x=-8;x<=8;++x) for (int y=-8;y<=8;++y) {
            back.rowX[3]=x*.7f;
            back.rowY[3]=y*.7f;
            if (!view.hidden(opaque(back),bounds)) continue;
            ++hidden;
            for (double w:{8.5,9.5}) for (double i:{-.5,.5}) for (double j:{-.5,.5}) {
                const auto u=(back.rowX[3]+i)/w,v=(back.rowY[3]+j)/w;
                double enter=0,leave=w;
                auto slab=[&](double origin,double ray,double half) {
                    if (std::abs(ray)<1.e-10) {
                        CHECK(std::abs(origin)<=half);
                        return;
                    }
                    const auto a=(-half-origin)/ray,b=(half-origin)/ray;
                    enter=std::max(enter,std::min(a,b));
                    leave=std::min(leave,std::max(a,b));
                };
                slab(3*s-.4*c,c*u-s,1.25);
                slab(.3,v,1);
                slab(-.4*s-3*c,s*u+c,.325);
                CHECK(enter<leave);
            }
        }
    }
    CHECK(hidden>500);
}

void silhouette() {
    MeshOcclusion view;
    MeshDraw front{.rowX={1.5f,1.5f,0,0},.rowY={-1.5f,1.5f,0,0},.rowW={0,0,-1,3}};
    MeshDraw back{.rowW={0,0,-1,8}};
    const auto bounds=unit();
    view.occluder(opaque(front));
    CHECK(view.hidden(opaque(back),bounds));
    back.rowX[3]=back.rowY[3]=3;
    CHECK(!view.hidden(opaque(back),bounds));
    // Nearest face is a diamond with |x/w|+|y/w| <= 1.5 / 2.5.
    // Every corner of every rejected box must be strictly inside that diamond.
    unsigned hidden{};
    for (int x=-24;x<=24;++x) for (int y=-24;y<=24;++y) {
        back.rowX[3]=.25f*x;
        back.rowY[3]=.25f*y;
        if (!view.hidden(opaque(back),bounds)) continue;
        ++hidden;
        CHECK((std::abs(back.rowX[3])+std::abs(back.rowY[3])+1.f)/7.5f < .6f);
    }
    CHECK(hidden>100);
}

void visibilityPyramid() {
    VisibilityGrid grid;
    constexpr auto w = grid.width, h = grid.height;
    for (unsigned i = 0; i < grid.depth.size(); ++i)
        grid.depth[i] = float(1 + (i * 313u) % (w * h)) / (w * h);
    // A hole straddling tile boundaries must remain visible in every ancestor.
    for (unsigned x : {w/2 - 1, w/2})
        for (unsigned y : {h/2 - 1, h/2}) grid.depth[y*w+x] = 0;
    const DepthPyramid pyramid(grid);
    for (unsigned level = 0; level < pyramid.levels; ++level) {
        const unsigned span = 1u << level;
        for (unsigned y = 0; y < h; y += span) {
            for (unsigned x = 0; x < w; x += span) {
                float expected = 1;
                for (unsigned dy = 0; dy < span; ++dy)
                    for (unsigned dx = 0; dx < span; ++dx)
                        expected = std::min(expected, grid.depth[(y + dy) * w + x + dx]);
                CHECK(pyramid.cells[pyramid.offset(level) + (y/span)*(w/span) + x/span] == expected);
            }
        }
    }
}

void visibilitySnapshots() {
    MeshOcclusion view;
    std::unique_ptr<VisibilityGrid> first, next;
    CHECK(!view.exportGrid(first) && !first);
    auto front = wall();
    auto blocker = opaque(front);
    blocker.pass = 1;
    view.occluder(blocker);
    const auto* grid = view.exportGrid(first);
    CHECK(grid && grid->matches(1,1) && !grid->matches(0,1) && !grid->matches(1,3));
    constexpr auto middle = (VisibilityGrid::height / 2) * VisibilityGrid::width + VisibilityGrid::width / 2;
    CHECK(grid->depth[middle] > 0);
    // A queued frame still uses the previous camera and its own coverage.
    view.begin();
    CHECK(!view.exportGrid(next) && !next);
    front.rowX[3] = 3;
    view.occluder(blocker);
    CHECK(view.exportGrid(next) && next->depth[middle] == 0 && grid->depth[middle] > 0);
    CHECK(view.exportGrid(first) == grid && first->depth[middle] == 0);
    blocker.visibility = 3;
    view.occluder(blocker);
    CHECK(!view.exportGrid(next));
    view.begin();
    CHECK(!view.exportGrid(first));
}
}

int main() {
    importedShells();
    depthAndCoverage();
    exclusions();
    silhouette();
    perspectives();
    visibilityPyramid();
    visibilitySnapshots();
}
